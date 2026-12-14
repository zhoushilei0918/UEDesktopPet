#if WITH_DEV_AUTOMATION_TESTS
#include "DesktopPetRuntime.h"
#include "Misc/AutomationTest.h"
#include "DesktopPetWidgetGeometry.h"
#include "Widgets/Input/SButton.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"

class FPetRestoreCheck : public IAutomationLatentCommand
{
 FAutomationTestBase* Test;
 UWorld* World = nullptr;
 ADesktopPetActor* Pet = nullptr;
 FDesktopPetRuntime* Runtime = nullptr;
 double Started = FPlatformTime::Seconds();
 bool Restoring = false;
 bool UseTrayCallback = false;
 bool CheckOrbit = false;
 bool CheckInput = false;
 int32 RestorePass = 0;
public:
 explicit FPetRestoreCheck(FAutomationTestBase* InTest,bool InUseTrayCallback=false,bool InCheckOrbit=false,bool InCheckInput=false)
  :Test(InTest),UseTrayCallback(InUseTrayCallback),CheckOrbit(InCheckOrbit),CheckInput(InCheckInput){}
 bool Update() override
 {
  if (!World)
  {
   const UWorld::InitializationValues Values=UWorld::InitializationValues().AllowAudioPlayback(false)
    .CreatePhysicsScene(false).RequiresHitProxies(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
   World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,GMaxRHIFeatureLevel,&Values);
   GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
   Pet=World->SpawnActor<ADesktopPetActor>();Pet->bAutoStart=false;
   auto Config=Pet->PetGetRuntimeConfig();Config.WindowSize=FIntPoint(64,64);Config.MinWindowSize=FIntPoint(16,16);
   Config.MaxWindowSize=FIntPoint(128,128);Config.SupersampleScale=1;Config.bHideGameWindow=false;
   Config.WindowPosition=FIntPoint(-10000,-10000);Config.bExitApplicationOnClose=false;
   Config.bAlwaysOnTop=UseTrayCallback;
   Config.WindowMode=EDesktopPetWindowMode::ToolWindow; // Old maps must not suppress normal Alt+Tab.
   Pet->PetApplyRuntimeConfig(Config);
   if(CheckOrbit)
   {
    Test->TestTrue(TEXT("Legacy actors allow orbit by default"),Pet->PetGetOrbitEnabled());
    Pet->PetSetOrbitEnabled(false); // Also works before creating a native window.
   }
   if(CheckInput)
   {
    Test->TestTrue(TEXT("Input enabled by default"),Pet->PetGetInputEnabled());
    Pet->PetSetInputEnabled(false);
   }
   if (!Test->TestTrue(TEXT("Start native pet"),Pet->PetStartDesktopWindow())) { Cleanup();return true; }
   Runtime=reinterpret_cast<FDesktopPetRuntime*>(GetWindowLongPtr(static_cast<HWND>(Pet->GetNativeWindowHandle()),GWLP_USERDATA));
   if(CheckOrbit){CheckOrbitControl();Cleanup();return true;}
   if(CheckInput)
   {
    CheckInputControl();
    if(!Pet->PetIsDesktopWindowRunning()){Cleanup();return true;}
    return false;
   }
   CheckSwitching(!UseTrayCallback);
   Pet->PetSetAlwaysOnTop(false);Pet->PetSetDraggable(false);Pet->Tick(1.f/60);
   CheckSwitching(true);
   Test->TestFalse(TEXT("Native topmost disabled"),(GetWindowLongPtr(Runtime->Window,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0);
   Test->TestFalse(TEXT("Runtime dragging disabled"),Runtime->Draggable);
   Pet->PetSetAlwaysOnTop(true);Pet->PetSetDraggable(true);Pet->Tick(1.f/60);
   Test->TestTrue(TEXT("Native topmost enabled"),(GetWindowLongPtr(Runtime->Window,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0);
   Test->TestTrue(TEXT("Runtime dragging enabled"),Runtime->Draggable);
   CheckSwitching(false);
   Pet->PetSetShowInTaskbar(true);Pet->Tick(1.f/60);
   CheckSwitching(false); // An old taskbar request cannot add a topmost pet to Alt+Tab.
   Pet->PetSetAlwaysOnTop(false);Pet->Tick(1.f/60);
   CheckSwitching(true);
  }
  Pet->Tick(1.f/60);
  if(CheckInput)
  {
   if(!Runtime->CapturedPixels.IsEmpty())
   {
    Test->TestFalse(TEXT("GPU frames complete while input stays disabled"),Pet->PetGetInputEnabled());
    Test->TestTrue(TEXT("Capture continues while input is disabled"),Runtime->CaptureSequence>0);
    Pet->PetRequestClose();Pet->Tick(1.f/60);
    Test->TestFalse(TEXT("Explicit close API still works"),Pet->PetIsDesktopWindowRunning());
    Cleanup();return true;
   }
   if(FPlatformTime::Seconds()-Started>30.)
   {Test->AddError(TEXT("Disabled input stopped frame capture"));Cleanup();return true;}
   return false;
  }
  if (!Restoring && !Runtime->CapturedPixels.IsEmpty())
  {
   // A captured button must cancel its click if the native surface is hidden before release.
   int32 Clicks=0;
   Runtime->VirtualWindow->SetContent(SNew(SButton).OnClicked_Lambda([&Clicks](){++Clicks;return FReply::Handled();}));
   auto* TestTarget=NewObject<UTextureRenderTarget2D>();TestTarget->AddToRoot();
   TestTarget->InitCustomFormat(64,64,PF_B8G8R8A8,true);TestTarget->UpdateResourceImmediate(true);
   Runtime->UIOrigin=FVector2D(-10000.,-10000.);Runtime->UIHitSize=FIntPoint(64,64);
   DesktopPetWidgetGeometry::DrawWindow(*Runtime->Renderer,TestTarget,Runtime->VirtualWindow.ToSharedRef(),
       Runtime->UIOrigin,FVector2D(64,64),1.f,1.f/60);
   FlushRenderingCommands();Runtime->Cursor=FVector2D(32,32);Runtime->PointerDown();
   Test->TestTrue(TEXT("Slate button captured the press"),Runtime->UIPressed);
   Test->TestTrue(TEXT("Hide native surface before mouse-up"),Runtime->Shell.HideToTray());
   Runtime->PointerUp();
   Test->TestEqual(TEXT("Hidden captured release cannot click"),Clicks,0);
   Runtime->VirtualWindow->SetContent(SNullWidget::NullWidget);TestTarget->RemoveFromRoot();
   Test->TestTrue(TEXT("Hide to real system tray"),Pet->PetHideToTray());
   CheckSwitching(false);
   Pet->PetSetAlwaysOnTop(RestorePass!=1);Pet->Tick(1.f/60);
   CheckSwitching(false);
   Test->TestFalse(TEXT("Changing topmost in tray cannot show old pixels"),IsWindowVisible(Runtime->Window)!=0);
   if(UseTrayCallback)
   {
    // Version 4 encodes icon ID in HIWORD(lParam), event in LOWORD(lParam).
    const UINT Events[]={WM_LBUTTONDBLCLK,NIN_SELECT,NIN_KEYSELECT};
    const UINT Event=Events[RestorePass];
    SendMessageW(Runtime->Window,WM_APP+0x470,MAKELPARAM(100,100),MAKELPARAM(Event,2));
    Test->TestFalse(TEXT("Other tray icon cannot request restore"),Runtime->RestoreRequested);
    SendMessageW(Runtime->Window,WM_APP+0x470,MAKELPARAM(100,100),MAKELPARAM(WM_MOUSEMOVE,1));
    Test->TestFalse(TEXT("Tray hover cannot request restore"),Runtime->RestoreRequested);
    SendMessageW(Runtime->Window,WM_APP+0x470,MAKELPARAM(100,100),MAKELPARAM(Event,1));
    Test->TestTrue(FString::Printf(TEXT("First tray callback 0x%04x requests restore"),Event),Runtime->RestoreRequested);
    if(!Runtime->RestoreRequested){Cleanup();return true;}
    Pet->Tick(1.f/60);
    Test->TestFalse(TEXT("First request consumed once"),Runtime->RestoreRequested);
    Test->TestTrue(TEXT("First request starts frame warmup"),Runtime->RestoreWarming);
    const uint64 FirstSequence=Runtime->RestoreFirstSequence;
    // Real double clicks include an activation on release; it must not restart warmup.
    SendMessageW(Runtime->Window,WM_APP+0x470,0,MAKELPARAM(NIN_SELECT,1));
    Pet->Tick(1.f/60);
    Test->TestEqual(TEXT("Duplicate callback preserves fresh-frame target"),Runtime->RestoreFirstSequence,FirstSequence);
   }
   else Test->TestTrue(TEXT("Accept restore request"),Pet->PetRestoreFromTray());
   Test->TestTrue(TEXT("Duplicate restore request is idempotent"),Pet->PetRestoreFromTray());
   Test->TestTrue(TEXT("Remain in tray while warming"),Pet->PetIsHiddenToTray());
   Test->TestFalse(TEXT("Old frame never shown on restore request"),IsWindowVisible(Runtime->Window)!=0);
   // A setting changed during GPU warmup must control the eventual visible window.
   Pet->PetSetAlwaysOnTop(RestorePass==1);
   Test->TestTrue(TEXT("Still warming after queuing topmost"),Pet->PetIsHiddenToTray());
   CheckSwitching(false);
   Restoring=true;
  }
  else if (Restoring && !Pet->PetIsHiddenToTray())
  {
   Test->TestTrue(TEXT("Visible after fresh GPU frames"),IsWindowVisible(Runtime->Window)!=0);
   Test->TestTrue(TEXT("Fresh capture sequence advanced twice"),Runtime->CaptureSequence>Runtime->RestoreFirstSequence);
   Test->TestFalse(TEXT("Warmup ended"),Runtime->RestoreWarming);
   CheckSwitching(RestorePass!=1);
   if(UseTrayCallback && ++RestorePass<3){Restoring=false;Started=FPlatformTime::Seconds();return false;}
   Cleanup();return true;
  }
  if (FPlatformTime::Seconds()-Started>30.)
  {
   Test->AddError(TEXT("Timed out waiting for native restore / GPU frames"));Cleanup();return true;
  }
  return false;
 }
 void CheckOrbitControl()
 {
  Test->TestFalse(TEXT("Pre-start disabled orbit survives window creation"),Pet->PetGetOrbitEnabled());
  AStaticMeshActor* Focus=World->SpawnActor<AStaticMeshActor>();
  Focus->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
  Pet->VisibleActorTag=NAME_None;
  Pet->PetSetInteractionTraceChannel(NAME_None);
  Pet->PetAddVisibleActor(Focus);
  Pet->PetSetOrbitSettings(FVector::ZeroVector,250.f,0.2f);
  Pet->PetSetOrbitFocusActor(Focus,false);
  Pet->PetSetOrbitRotation(FRotator::ZeroRotator);
  Runtime->VirtualWindow->SetContent(SNullWidget::NullWidget);
  Runtime->SceneAlpha.Init(255,Runtime->DisplaySize.X*Runtime->DisplaySize.Y);
  Runtime->Cursor=FVector2D(32,32);
  if(!Test->TestTrue(TEXT("Scene picking reaches the focus actor"),Runtime->PickWindowActor(Runtime->Cursor)==Focus)) return;
  const bool WasDraggable=Pet->PetGetDraggable(),WasZoomEnabled=Pet->PetGetWheelZoomEnabled();
  auto RightUp=[this](){SendMessageW(Runtime->Window,WM_RBUTTONUP,0,MAKELPARAM(32,32));};

  Runtime->PointerDown(EKeys::RightMouseButton);
  Test->TestFalse(TEXT("Disabled orbit blocks a fresh right-button gesture"),Runtime->OrbitDragging);
  Test->TestTrue(TEXT("Disabling orbit keeps right-click input available"),Runtime->NativePressed.Contains(EKeys::RightMouseButton));
  RightUp();
  Pet->PetSetOrbitEnabled(true);
  Runtime->PointerDown(EKeys::RightMouseButton);
  Test->TestTrue(TEXT("Enabled orbit starts on right-button press"),Runtime->OrbitDragging);
  Runtime->MoveOrbit(FVector2D(12,6));
  Test->TestFalse(TEXT("Enabled mouse movement rotates camera"),Pet->OrbitRotation.Equals(FRotator::ZeroRotator));
  const FRotator HeldRotation=Pet->OrbitRotation;
  const FTransform HeldCamera=Pet->Capture->GetComponentTransform();
  const float HeldDistance=Pet->OrbitDistance;
  const FVector HeldOffset=Pet->OrbitCenterOffset;
  Pet->PetSetOrbitEnabled(false);
  Pet->PetSetOrbitEnabled(false);
  Test->TestFalse(TEXT("Disable immediately ends an active orbit"),Runtime->OrbitDragging);
  Test->TestTrue(TEXT("Disable preserves focus"),Pet->PetGetOrbitFocusActor()==Focus);
  Test->TestTrue(TEXT("Disable preserves camera transform"),Pet->Capture->GetComponentTransform().Equals(HeldCamera));
  Test->TestEqual(TEXT("Disable preserves distance"),Pet->OrbitDistance,HeldDistance);
  Test->TestTrue(TEXT("Disable preserves center offset"),Pet->OrbitCenterOffset.Equals(HeldOffset));
  Test->TestTrue(TEXT("Held right button retains its release pairing"),Runtime->NativePressed.Contains(EKeys::RightMouseButton));
  Test->TestTrue(TEXT("Held input retains capture until release"),GetCapture()==Runtime->Window);
  Runtime->MoveOrbit(FVector2D(30,20));
  Test->TestTrue(TEXT("Disabled mouse movement cannot rotate"),Pet->OrbitRotation.Equals(HeldRotation));
  Pet->PetSetOrbitEnabled(true);
  Runtime->MoveOrbit(FVector2D(30,20));
  Test->TestFalse(TEXT("Re-enable does not resume a cancelled held gesture"),Runtime->OrbitDragging);
  Test->TestTrue(TEXT("Re-enable does not jump the view"),Pet->OrbitRotation.Equals(HeldRotation));
  RightUp();
  Test->TestFalse(TEXT("Normal release clears the right-button state"),Runtime->NativePressed.Contains(EKeys::RightMouseButton));
  Test->TestTrue(TEXT("Normal release clears mouse capture"),GetCapture()!=Runtime->Window);
  Runtime->PointerDown(EKeys::RightMouseButton);
  Runtime->MoveOrbit(FVector2D(10,0));
  Test->TestFalse(TEXT("Fresh gesture rotates after re-enable"),Pet->OrbitRotation.Equals(HeldRotation));
  RightUp();

  Pet->PetSetOrbitEnabled(false);
  const FRotator ScriptRotation(10,20,0);
  Pet->PetSetOrbitRotation(ScriptRotation);
  Test->TestTrue(TEXT("Explicit camera API remains usable while mouse orbit is disabled"),Pet->OrbitRotation.Equals(ScriptRotation));
  const FVector BeforeFollow=Pet->Capture->GetComponentLocation();
  const FVector Translation(30,40,50);
  Focus->SetActorLocation(Focus->GetActorLocation()+Translation);
  Pet->Tick(1.f/60);
  Test->TestTrue(TEXT("Disabled mouse orbit still follows the focus actor"),
      Pet->Capture->GetComponentLocation().Equals(BeforeFollow+Translation,0.01));
  Test->TestFalse(TEXT("Other runtime config application preserves disabled orbit"),Pet->PetGetOrbitEnabled());
  Test->TestEqual(TEXT("Orbit toggle leaves dragging permission alone"),Pet->PetGetDraggable(),WasDraggable);
  Test->TestEqual(TEXT("Orbit toggle leaves wheel zoom permission alone"),Pet->PetGetWheelZoomEnabled(),WasZoomEnabled);
  Test->TestTrue(TEXT("Window drag remains usable while orbit is disabled"),Runtime->BeginDrag());
  Runtime->FinishDrag();
  Pet->PetResetView();
  Test->TestTrue(TEXT("Reset view retains its original behavior"),Pet->OrbitRotation.Equals(FRotator(0,-90,0)));
  Test->TestFalse(TEXT("Reset view does not re-enable mouse orbit"),Pet->PetGetOrbitEnabled());
  Pet->PetStopDesktopWindow();
  Test->TestFalse(TEXT("Stopping window preserves orbit permission"),Pet->PetGetOrbitEnabled());
  if(Test->TestTrue(TEXT("Restart native window with orbit disabled"),Pet->PetStartDesktopWindow()))
   Test->TestFalse(TEXT("Restart keeps disabled orbit"),Pet->PetGetOrbitEnabled());
 }
 void CheckInputControl()
 {
  Test->TestFalse(TEXT("Pre-start input setting survives creation"),Pet->PetGetInputEnabled());
  Test->TestFalse(TEXT("Disabled input rejects explicit focus"),Pet->PetRequestFocus());
  Test->TestFalse(TEXT("Disabled input rejects manual drag"),Pet->PetBeginWindowDrag());
  AStaticMeshActor* Focus=World->SpawnActor<AStaticMeshActor>();
  Focus->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
  Pet->VisibleActorTag=NAME_None;
  Pet->PetSetInteractionTraceChannel(NAME_None);
  Pet->PetAddVisibleActor(Focus);
  Pet->PetSetOrbitFocusActor(Focus,false);
  Pet->PetSetOrbitRotation(FRotator::ZeroRotator);
  Runtime->VirtualWindow->SetContent(SNullWidget::NullWidget);
  Runtime->SceneAlpha.Init(255,Runtime->DisplaySize.X*Runtime->DisplaySize.Y);
  Runtime->Cursor=FVector2D(32,32);
  Test->TestTrue(TEXT("Disabled input excludes scene picking"),Runtime->PickActor(Runtime->Cursor)==nullptr);
  Runtime->PointerDown();Runtime->PointerDown(EKeys::RightMouseButton);
  Test->TestTrue(TEXT("Disabled presses retain no held buttons"),Runtime->NativePressed.IsEmpty());
  Pet->PetSetInputEnabled(true);
  Test->TestTrue(TEXT("Re-enable restores scene picking"),Runtime->PickActor(Runtime->Cursor)==Focus);
  Runtime->PointerDown();
  Test->TestTrue(TEXT("Enabled scene press begins dragging"),Pet->PetIsWindowDragging());
  Test->TestTrue(TEXT("Enabled scene press records hover"),Pet->PetGetHoveredActor()==Focus);
  Runtime->InputState.HandleMessage(WM_LBUTTONDOWN,0);
  Pet->PetSetInputEnabled(false);
  Test->TestFalse(TEXT("Disable cancels active drag immediately"),Pet->PetIsWindowDragging());
  Test->TestTrue(TEXT("Disable releases native capture"),GetCapture()!=Runtime->Window);
  Test->TestTrue(TEXT("Disable clears hover"),Pet->PetGetHoveredActor()==nullptr);
  Test->TestFalse(TEXT("Disable clears queried mouse snapshot"),Runtime->InputState.IsKeyDown(VK_LBUTTON,false,true));
  Test->TestFalse(TEXT("Disabled keyboard query is false"),Pet->PetIsInputKeyDown(EKeys::A));
  const UINT MouseMessages[]={WM_LBUTTONDOWN,WM_LBUTTONDBLCLK,WM_RBUTTONDOWN,WM_MBUTTONDOWN,WM_XBUTTONDOWN};
  for(UINT Message:MouseMessages) SendMessageW(Runtime->Window,Message,0,MAKELPARAM(32,32));
  Test->TestTrue(TEXT("Native disabled presses cannot recreate held state"),Runtime->NativePressed.IsEmpty());
  Test->TestFalse(TEXT("Native disabled presses cannot update key snapshot"),Runtime->InputState.IsKeyDown(VK_LBUTTON,false,true));
  SendMessageW(Runtime->Window,WM_CLOSE,0,0);
  SendMessageW(Runtime->Window,WM_SYSCOMMAND,SC_CLOSE,0);
  Test->TestFalse(TEXT("Native user close cannot interrupt exit animation"),Runtime->CloseRequested);
  Test->TestFalse(TEXT("Disabled input cannot open config menu"),Pet->PetOpenConfigWidget());
  Pet->PetSetInputEnabled(true);
  Test->TestFalse(TEXT("Re-enable never resumes the old drag"),Pet->PetIsWindowDragging());
  Runtime->PointerDown(EKeys::RightMouseButton);
  Test->TestTrue(TEXT("Fresh right press begins orbit"),Runtime->OrbitDragging);
  Runtime->MoveOrbit(FVector2D(10,5));
  const FRotator HeldRotation=Pet->OrbitRotation;
  Pet->PetSetInputEnabled(false);
  Runtime->MoveOrbit(FVector2D(50,30));
  Test->TestFalse(TEXT("Disable cancels orbit immediately"),Runtime->OrbitDragging);
  Test->TestTrue(TEXT("Disabled movement leaves camera rotation alone"),Pet->OrbitRotation.Equals(HeldRotation));
  Pet->PetSetInputEnabled(true);
  Runtime->CapturedPixels.Init(FColor::White,64*64);
  Test->TestTrue(TEXT("Wheel starts a zoom before disable"),Pet->PetZoomAtScreenPosition(1.f,FVector2D(-9968,-9968)));
  const float HeldScale=Pet->PetGetDisplayScale();
  Pet->PetSetInputEnabled(false);
  Test->TestFalse(TEXT("Disable stops smooth zoom immediately"),Pet->PetIsZooming());
  Test->TestEqual(TEXT("Zoom stops at the currently displayed scale"),Pet->PetGetZoomTargetScale(),HeldScale);
  Test->TestFalse(TEXT("Wheel API respects total input switch"),Pet->PetZoomAtScreenPosition(1.f,FVector2D(-9968,-9968)));
  Test->TestTrue(TEXT("Drag permission preserved"),Pet->PetGetDraggable());
  Test->TestTrue(TEXT("Orbit permission preserved"),Pet->PetGetOrbitEnabled());
  Test->TestTrue(TEXT("Wheel permission preserved"),Pet->PetGetWheelZoomEnabled());

  // Real Slate widgets: cancel captured presses, MouseUp-only buttons, and disable from OnPressed.
  int32 Clicks=0,Presses=0;
  auto* TestTarget=NewObject<UTextureRenderTarget2D>();TestTarget->AddToRoot();
  TestTarget->InitCustomFormat(64,64,PF_B8G8R8A8,true);TestTarget->UpdateResourceImmediate(true);
  auto DrawButton=[this,TestTarget](TSharedRef<SButton> Button)
  {
   Runtime->VirtualWindow->SetContent(Button);
   Runtime->UIOrigin=FVector2D(-10000.,-10000.);Runtime->UIHitSize=FIntPoint(64,64);
   DesktopPetWidgetGeometry::DrawWindow(*Runtime->Renderer,TestTarget,Runtime->VirtualWindow.ToSharedRef(),
       Runtime->UIOrigin,FVector2D(64,64),1.f,1.f/60);
   FlushRenderingCommands();Runtime->Cursor=FVector2D(32,32);
  };
  const auto Button=SNew(SButton).OnPressed_Lambda([&Presses](){++Presses;})
   .OnClicked_Lambda([&Clicks](){++Clicks;return FReply::Handled();});
  DrawButton(Button);
  Runtime->PointerDown();Runtime->PointerUp();
  Test->TestEqual(TEXT("Disabled UI never receives a press"),Presses,0);
  Pet->PetSetInputEnabled(true);Runtime->PointerDown();
  Test->TestTrue(TEXT("UI button is held before disable"),Button->IsPressed());
  Pet->PetSetInputEnabled(false);Pet->PetSetInputEnabled(false);
  Test->TestFalse(TEXT("Disable resets button pressed appearance"),Button->IsPressed());
  Test->TestFalse(TEXT("Disable releases this virtual user's capture"),
      FSlateApplication::Get().GetUser(Runtime->VirtualUser->GetUserIndex())->HasAnyCapture());
  Runtime->PointerUp();
  SendMessageW(Runtime->Window,WM_LBUTTONUP,0,MAKELPARAM(32,32));
  Test->TestEqual(TEXT("Cancelling a held button never clicks"),Clicks,0);
  Pet->PetSetInputEnabled(true);Runtime->PointerUp();
  Test->TestEqual(TEXT("Late release after re-enable cannot click"),Clicks,0);
  Runtime->PointerDown();
  Test->TestEqual(TEXT("Fresh UI press works after re-enable"),Presses,2);
  Pet->PetSetInputEnabled(false);
  const auto MouseUpButton=SNew(SButton).ClickMethod(EButtonClickMethod::MouseUp)
   .OnClicked_Lambda([&Clicks](){++Clicks;return FReply::Handled();});
  DrawButton(MouseUpButton);
  Pet->PetSetInputEnabled(true);Runtime->PointerDown();Pet->PetSetInputEnabled(false);Runtime->PointerUp();
  Test->TestEqual(TEXT("Cancellation never synthesizes MouseUp-only clicks"),Clicks,0);
  const auto ReentrantButton=SNew(SButton).OnPressed_Lambda([this](){Pet->PetSetInputEnabled(false);})
   .OnClicked_Lambda([&Clicks](){++Clicks;return FReply::Handled();});
  DrawButton(ReentrantButton);
  Pet->PetSetInputEnabled(true);Runtime->PointerDown();
  Test->TestFalse(TEXT("OnPressed can disable input synchronously"),Pet->PetGetInputEnabled());
  Test->TestFalse(TEXT("Late Slate capture after OnPressed is cancelled"),
      FSlateApplication::Get().GetUser(Runtime->VirtualUser->GetUserIndex())->HasAnyCapture());
  Test->TestFalse(TEXT("Reentrant disable clears button state"),ReentrantButton->IsPressed());
  Test->TestTrue(TEXT("Reentrant disable leaves no native capture"),GetCapture()!=Runtime->Window);
  Runtime->PointerUp();
  Test->TestEqual(TEXT("Reentrant disable cannot click on release"),Clicks,0);
  Runtime->VirtualWindow->SetContent(SNullWidget::NullWidget);TestTarget->RemoveFromRoot();

  // Programmatic animation/following and independent permission settings still work.
  Pet->PetSetOrbitRotation(FRotator(10,20,0));
  Test->TestTrue(TEXT("Programmatic view animation remains available"),Pet->OrbitRotation.Equals(FRotator(10,20,0)));
  const FVector BeforeFollow=Pet->Capture->GetComponentLocation(),Translation(30,40,50);
  Focus->SetActorLocation(Focus->GetActorLocation()+Translation);
  Pet->Tick(1.f/60);
  Test->TestTrue(TEXT("Disabled input still follows focus actor"),Pet->Capture->GetComponentLocation().Equals(BeforeFollow+Translation,0.01));
  Pet->PetSetDraggable(false);Pet->PetSetOrbitEnabled(false);Pet->PetSetWheelZoomEnabled(false);Pet->Tick(1.f/60);
  Pet->PetSetInputEnabled(true);
  Test->TestFalse(TEXT("Re-enable preserves disabled drag permission"),Pet->PetGetDraggable());
  Test->TestFalse(TEXT("Re-enable preserves disabled orbit permission"),Pet->PetGetOrbitEnabled());
  Test->TestFalse(TEXT("Re-enable preserves disabled wheel permission"),Pet->PetGetWheelZoomEnabled());
  Pet->PetSetInputEnabled(false);
  Test->TestTrue(TEXT("Programmatic hide still works"),Pet->PetHideToTray());
  SendMessageW(Runtime->Window,WM_APP+0x470,0,MAKELPARAM(NIN_SELECT,1));
  SendMessageW(Runtime->Window,WM_APP+0x470,0,MAKELPARAM(WM_LBUTTONDBLCLK,1));
  SendMessageW(Runtime->Window,WM_APP+0x470,0,MAKELPARAM(NIN_KEYSELECT,1));
  Test->TestFalse(TEXT("Disabled tray activation cannot restore"),Runtime->RestoreRequested);
  Pet->PetSetInputEnabled(true);
  SendMessageW(Runtime->Window,WM_APP+0x470,0,MAKELPARAM(NIN_SELECT,1));
  Test->TestTrue(TEXT("Re-enabled tray activation restores normally"),Runtime->RestoreRequested);
  Pet->PetSetInputEnabled(false);
  Pet->PetStopDesktopWindow();
  Test->TestFalse(TEXT("Stop preserves total input switch"),Pet->PetGetInputEnabled());
  if(Test->TestTrue(TEXT("Restart a pet with input disabled"),Pet->PetStartDesktopWindow()))
  {
   Runtime=reinterpret_cast<FDesktopPetRuntime*>(GetWindowLongPtr(static_cast<HWND>(Pet->GetNativeWindowHandle()),GWLP_USERDATA));
   Test->TestFalse(TEXT("Restart preserves total input switch"),Pet->PetGetInputEnabled());
   // A fresh runtime has no fake pixels; the latent phase waits for real GPU readback.
   Test->TestTrue(TEXT("New runtime starts without captured pixels"),Runtime->CapturedPixels.IsEmpty());
  }
 }

 void CheckSwitching(bool Expected)
 {
  const HWND Window=Runtime->Window;
  const LONG_PTR Style=GetWindowLongPtr(Window,GWL_EXSTYLE);
  Test->TestEqual(TEXT("Alt+Tab application identity"),(Style&WS_EX_APPWINDOW)!=0,Expected);
  Test->TestEqual(TEXT("Tool window exclusion"),(Style&WS_EX_TOOLWINDOW)!=0,!Expected);
  Test->TestFalse(TEXT("Pet remains activatable"),(Style&WS_EX_NOACTIVATE)!=0);
  Test->TestTrue(TEXT("Layered pet rendering preserved"),(Style&WS_EX_LAYERED)!=0);
  Test->TestTrue(TEXT("Original native handle preserved"),Window==Pet->GetNativeWindowHandle());
  Test->TestTrue(TEXT("Pet is an unowned top-level window"),GetWindow(Window,GW_OWNER)==nullptr);
  RECT Before{},After{};GetWindowRect(Window,&Before);
  const bool WasVisible=IsWindowVisible(Window)!=0;
  SendMessageW(Window,RegisterWindowMessageW(L"TaskbarButtonCreated"),0,0);
  Runtime->ApplyWindowMode(); // Repeated policy application must be harmless.
  GetWindowRect(Window,&After);
  Test->TestTrue(TEXT("Shell refresh preserves bounds"),EqualRect(&Before,&After)!=0);
  Test->TestEqual(TEXT("Shell refresh preserves visibility"),IsWindowVisible(Window)!=0,WasVisible);
  Test->TestEqual(TEXT("Shell refresh preserves styles"),GetWindowLongPtr(Window,GWL_EXSTYLE),Style);
  DWORD Affinity=0;
  Test->TestTrue(TEXT("Capture policy remains readable"),GetWindowDisplayAffinity(Window,&Affinity)!=0);
  Test->TestEqual(TEXT("Switching does not change capture permission"),Affinity,
      static_cast<DWORD>(Runtime->Config.bAllowScreenCapture?WDA_NONE:WDA_EXCLUDEFROMCAPTURE));
 }
 void Cleanup()
 {
  if(Pet)Pet->PetStopDesktopWindow();
  if(World){World->DestroyWorld(false);GEngine->DestroyWorldContext(World);World=nullptr;}
 }
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetRestoreTest,"DesktopPet.Window.RestoreFreshFrame",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPetRestoreTest::RunTest(const FString&)
{
 ADD_LATENT_AUTOMATION_COMMAND(FPetRestoreCheck(this));
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetTrayFirstRestoreTest,"DesktopPet.Window.FirstTrayActivation",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPetTrayFirstRestoreTest::RunTest(const FString&)
{
 ADD_LATENT_AUTOMATION_COMMAND(FPetRestoreCheck(this,true));
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetOrbitEnabledTest,"DesktopPet.Window.OrbitEnabled",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPetOrbitEnabledTest::RunTest(const FString&)
{
 ADD_LATENT_AUTOMATION_COMMAND(FPetRestoreCheck(this,false,true));
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetInputEnabledTest,"DesktopPet.Window.InputEnabled",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPetInputEnabledTest::RunTest(const FString&)
{
 ADD_LATENT_AUTOMATION_COMMAND(FPetRestoreCheck(this,false,false,true));
 return true;
}
#endif
