#if WITH_DEV_AUTOMATION_TESTS
#include "DesktopPetActor.h"
#include "DesktopPetSettings.h"
#include "DesktopPetWindowHit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetWindowFlagsTest, "DesktopPet.Window.PendingFlags",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPetWindowFlagsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ADesktopPetActor* Pet = World->SpawnActor<ADesktopPetActor>();
    Pet->bAutoStart = false;
    for (int32 Pass = 0; Pass < 6; ++Pass)
    {
        const bool Value = Pass % 2 == 0;
        Pet->PetSetAlwaysOnTop(Value);
        Pet->PetSetDraggable(!Value);
        Pet->PetSetTargetFrameRate(30 + Pass);
        TestEqual(TEXT("Sequential setters preserve topmost"), Pet->PetGetAlwaysOnTop(), Value);
        TestEqual(TEXT("Sequential setters preserve draggable"), Pet->PetGetDraggable(), !Value);
    }
    World->DestroyWorld(false);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetWindowOcclusionTest, "DesktopPet.Window.Occlusion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPetWindowOcclusionTest::RunTest(const FString&)
{
    WNDCLASSW Class{}; Class.lpfnWndProc = DefWindowProcW; Class.hInstance = GetModuleHandleW(nullptr);
    Class.lpszClassName = L"DesktopPetOcclusionTestWindow"; RegisterClassW(&Class);
    const HWND Pet = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, Class.lpszClassName, L"Pet input test",
        WS_POPUP, 20, 20, 32, 32, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    const HWND Cover = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, Class.lpszClassName, L"Cover input test",
        WS_POPUP, 20, 20, 16, 32, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!Pet || !Cover) { if (Pet) DestroyWindow(Pet); if (Cover) DestroyWindow(Cover); return false; }
    SetWindowPos(Pet, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    RECT TestRect{};GetWindowRect(Pet,&TestRect);
    AddInfo(FString::Printf(TEXT("Pet=%p Hit=%p Root=%p Rect=%d,%d,%d,%d visible=%d enabled=%d iconic=%d"),
        Pet,WindowFromPoint(POINT{24,24}),GetAncestor(WindowFromPoint(POINT{24,24}),GA_ROOT),
        TestRect.left,TestRect.top,TestRect.right,TestRect.bottom,IsWindowVisible(Pet),IsWindowEnabled(Pet),IsIconic(Pet)));
    TestTrue(TEXT("Visible pet receives input"), DesktopPetWindowHit::CanReceivePointer(Pet, POINT{24,24}));
    SetWindowPos(Cover, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    TestFalse(TEXT("Covered pixel blocks hover and clicks"), DesktopPetWindowHit::CanReceivePointer(Pet, POINT{24,24}));
    TestTrue(TEXT("Uncovered part remains interactive"), DesktopPetWindowHit::CanReceivePointer(Pet, POINT{44,24}));
    ShowWindow(Cover, SW_HIDE);
    TestTrue(TEXT("Removing cover restores input"), DesktopPetWindowHit::CanReceivePointer(Pet, POINT{24,24}));
    ShowWindow(Pet, SW_HIDE);
    TestFalse(TEXT("Hidden pet cannot receive input"), DesktopPetWindowHit::CanReceivePointer(Pet, POINT{24,24}));
    DestroyWindow(Cover); DestroyWindow(Pet);
    UnregisterClassW(Class.lpszClassName, Class.hInstance);
    return !HasAnyErrors();
}
#endif
