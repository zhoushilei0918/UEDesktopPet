#if WITH_DEV_AUTOMATION_TESTS

#include "DesktopPetActor.h"
#include "Components/ChildActorComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

namespace DesktopPetVisibilityTests
{
    struct FFixture
    {
        UWorld* World;
        ADesktopPetActor* Pet;
        USceneCaptureComponent2D* Opacity;

        FFixture()
        {
            const UWorld::InitializationValues Values = UWorld::InitializationValues()
                .AllowAudioPlayback(false).CreatePhysicsScene(false).RequiresHitProxies(false)
                .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
            World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true,
                ERHIFeatureLevel::Num, &Values);
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            Pet = World->SpawnActor<ADesktopPetActor>();
            Pet->bAutoStart = false;
            Pet->VisibleActorTag = NAME_None;
            // 测试双通道名单，不启动原生窗口或创建渲染目标。
            Opacity = NewObject<USceneCaptureComponent2D>(Pet);
            FindFProperty<FObjectProperty>(ADesktopPetActor::StaticClass(), TEXT("OpacityCapture"))
                ->SetObjectPropertyValue_InContainer(Pet, Opacity);
            Pet->PetRefreshVisibleActors();
        }

        ~FFixture()
        {
            World->DestroyWorld(false);
            GEngine->DestroyWorldContext(World);
        }

        AActor* Actor() { return World->SpawnActor<AActor>(); }

        UStaticMeshComponent* Component(AActor* Owner)
        {
            UStaticMeshComponent* Result = NewObject<UStaticMeshComponent>(Owner);
            Owner->AddInstanceComponent(Result);
            if (!Owner->GetRootComponent()) Owner->SetRootComponent(Result);
            Result->RegisterComponent();
            return Result;
        }

        void Expect(FAutomationTestBase& Test, const TCHAR* Label, UPrimitiveComponent* Component, bool bVisible)
        {
            Test.TestEqual(FString(Label) + TEXT(" / color"), Pet->Capture->ShowOnlyComponents.Contains(Component), bVisible);
            Test.TestEqual(FString(Label) + TEXT(" / opacity"), Opacity->ShowOnlyComponents.Contains(Component), bVisible);
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetVisibilityIsolationTest, "DesktopPet.Visibility.IncrementalIsolation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPetVisibilityIsolationTest::RunTest(const FString&)
{
    DesktopPetVisibilityTests::FFixture F;
    AActor* Existing = F.Actor();
    UPrimitiveComponent* ExistingMesh = F.Component(Existing);
    F.Pet->PetAddVisibleActor(Existing);
    // 模拟另一条 Notify 新生成、尚未登记的粒子。增量操作不能顺带显示它。
    UPrimitiveComponent* UnregisteredFX = F.Component(Existing);
    AActor* EffectOwner = F.Actor();
    UPrimitiveComponent* Effect = F.Component(EffectOwner);
    F.Pet->PetAddVisibleComponent(Effect);
    F.Pet->PetAddVisibleComponent(Effect);
    TestEqual(TEXT("Duplicate component registration is idempotent"), F.Pet->VisibleComponents.Num(), 1);
    F.Expect(*this, TEXT("Target appears"), Effect, true);
    F.Expect(*this, TEXT("Existing mesh remains"), ExistingMesh, true);
    F.Expect(*this, TEXT("Other FX is not discovered by Add"), UnregisteredFX, false);
    F.Pet->PetRemoveVisibleComponent(Effect);
    F.Pet->PetRemoveVisibleComponent(Effect);
    F.Expect(*this, TEXT("Target disappears"), Effect, false);
    F.Expect(*this, TEXT("Other FX is not discovered by Remove"), UnregisteredFX, false);
    F.Pet->PetAddVisibleActor(EffectOwner);
    F.Pet->PetRemoveVisibleActor(EffectOwner);
    F.Expect(*this, TEXT("Actor changes leave other FX alone"), UnregisteredFX, false);
    F.Pet->PetAddVisibleComponent(nullptr);
    F.Pet->PetRemoveVisibleComponent(nullptr);
    F.Pet->PetAddVisibleActor(nullptr);
    F.Pet->PetRemoveVisibleActor(nullptr);
    F.Expect(*this, TEXT("Null operations do not trigger a refresh"), UnregisteredFX, false);
    F.Pet->PetRefreshVisibleActors();
    F.Expect(*this, TEXT("Explicit full refresh still discovers new components"), UnregisteredFX, true);
    F.Pet->PetAddVisibleActor(Existing);
    UPrimitiveComponent* NewMesh = F.Component(Existing);
    F.Pet->PetAddVisibleActor(Existing);
    F.Expect(*this, TEXT("Repeated actor Add discovers its own new components"), NewMesh, true);
    TestEqual(TEXT("Duplicate actor registration is idempotent"), F.Pet->VisibleActors.Num(), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetVisibilityOverlapTest, "DesktopPet.Visibility.OverlappingSources",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPetVisibilityOverlapTest::RunTest(const FString&)
{
    DesktopPetVisibilityTests::FFixture F;
    AActor* Owner = F.Actor();
    UPrimitiveComponent* A = F.Component(Owner);
    UPrimitiveComponent* B = F.Component(Owner);
    F.Pet->PetAddVisibleActor(Owner);
    F.Pet->PetAddVisibleComponent(A);
    F.Pet->PetRemoveVisibleActor(Owner);
    F.Expect(*this, TEXT("Explicit component survives actor removal"), A, true);
    F.Expect(*this, TEXT("Other component is removed"), B, false);
    F.Pet->PetAddVisibleActor(Owner);
    F.Pet->PetRemoveVisibleComponent(A);
    F.Expect(*this, TEXT("Actor inclusion survives component deregistration"), A, true);
    F.Pet->VisibleActorTag = TEXT("VisibilityTest");
    Owner->Tags.Add(F.Pet->VisibleActorTag);
    F.Pet->PetRemoveVisibleActor(Owner);
    F.Expect(*this, TEXT("Tag preserves actor components"), B, true);
    Owner->Tags.Remove(F.Pet->VisibleActorTag);
    F.Pet->PetRemoveVisibleActor(Owner);
    F.Expect(*this, TEXT("No remaining source removes A"), A, false);
    F.Expect(*this, TEXT("No remaining source removes B"), B, false);
    UPrimitiveComponent* Own = F.Component(F.Pet);
    F.Pet->bIncludeOwnComponents = true;
    F.Pet->PetAddVisibleComponent(Own);
    F.Pet->PetRemoveVisibleComponent(Own);
    F.Expect(*this, TEXT("Own-component rule survives deregistration"), Own, true);
    F.Pet->bIncludeOwnComponents = false;
    F.Pet->PetRemoveVisibleComponent(Own);
    F.Expect(*this, TEXT("Disabling final own-component source allows removal"), Own, false);
    F.Pet->PetAddVisibleComponent(B);
    B->DestroyComponent();
    F.Pet->PetRemoveVisibleComponent(B);
    TestFalse(TEXT("Destroyed components can be deregistered"), F.Pet->VisibleComponents.Contains(B));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPetVisibilityChildActorTest, "DesktopPet.Visibility.ChildActorSources",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPetVisibilityChildActorTest::RunTest(const FString&)
{
    DesktopPetVisibilityTests::FFixture F;
    AActor* Parent = F.Actor();
    F.Component(Parent);
    UChildActorComponent* ChildComponent = NewObject<UChildActorComponent>(Parent);
    Parent->AddInstanceComponent(ChildComponent);
    ChildComponent->SetupAttachment(Parent->GetRootComponent());
    ChildComponent->SetChildActorClass(AStaticMeshActor::StaticClass());
    ChildComponent->RegisterComponent();
    AActor* Child = ChildComponent->GetChildActor();
    if (!TestNotNull(TEXT("Child actor is created"), Child)) return false;
    UPrimitiveComponent* Mesh = F.Component(Child);
    F.Pet->PetAddVisibleActor(Parent);
    F.Expect(*this, TEXT("Adding parent includes child components"), Mesh, true);
    F.Pet->PetAddVisibleComponent(Mesh);
    F.Pet->PetRemoveVisibleComponent(Mesh);
    F.Expect(*this, TEXT("Parent inclusion survives child component removal"), Mesh, true);
    F.Pet->PetAddVisibleActor(Child);
    F.Pet->PetRemoveVisibleActor(Parent);
    F.Expect(*this, TEXT("Explicit child survives parent removal"), Mesh, true);
    F.Pet->PetRemoveVisibleActor(Child);
    F.Expect(*this, TEXT("Removing final child source hides its component"), Mesh, false);
    F.Pet->VisibleActorTag = TEXT("VisibilityTestParent");
    Parent->Tags.Add(F.Pet->VisibleActorTag);
    F.Pet->PetAddVisibleComponent(Mesh);
    F.Pet->PetRemoveVisibleComponent(Mesh);
    F.Expect(*this, TEXT("Parent tag also covers child components"), Mesh, true);
    // 普通 AttachToActor 不属于 ShowOnlyActorComponents 的 ChildActor 递归规则。
    AActor* Attached = F.Actor();
    UPrimitiveComponent* AttachedMesh = F.Component(Attached);
    Attached->AttachToActor(Parent, FAttachmentTransformRules::KeepRelativeTransform);
    F.Pet->PetAddVisibleComponent(AttachedMesh);
    F.Pet->PetRemoveVisibleComponent(AttachedMesh);
    F.Expect(*this, TEXT("Ordinary attachment does not inherit actor inclusion"), AttachedMesh, false);
    return true;
}

#endif
