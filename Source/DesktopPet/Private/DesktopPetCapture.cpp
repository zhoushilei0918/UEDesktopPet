#include "DesktopPetActor.h"
#include "DesktopPetRuntime.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"

namespace
{
    /** 只核对目标组件的其他登记来源；ChildActor 的父级与全量收集规则保持一致。 */
    bool IsPetComponentIncluded(const ADesktopPetActor& Pet, UPrimitiveComponent* Component)
    {
        if (!IsValid(Component)) return false;
        if (Pet.VisibleComponents.Contains(Component)) return true;

        for (AActor* Actor = Component->GetOwner(); IsValid(Actor); Actor = Actor->GetParentActor())
        {
            if ((Pet.bIncludeOwnComponents && Actor == &Pet) || Pet.VisibleActors.Contains(Actor) ||
                (!Pet.VisibleActorTag.IsNone() && Actor->GetWorld() == Pet.GetWorld() &&
                 Actor->ActorHasTag(Pet.VisibleActorTag)))
            {
                return true;
            }
        }
        return false;
    }

    void UpdatePetCaptureComponent(USceneCaptureComponent2D* Capture, UPrimitiveComponent* Component, bool bInclude)
    {
        if (!IsValid(Capture)) return;
        Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        if (bInclude)
        {
            Capture->ShowOnlyComponent(Component);
        }
        else
        {
            Capture->RemoveShowOnlyComponent(Component);
        }
    }
}

/** 场景捕获的白名单对 StaticMesh、SkeletalMesh、Niagara 等 PrimitiveComponent 一视同仁。 */
void ADesktopPetActor::PetRefreshVisibleActors()
{
    if (!IsValid(Capture)) return;
    Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
    Capture->ShowOnlyActors.Reset();
    Capture->ShowOnlyComponents.Reset();
    if (bIncludeOwnComponents)
    {
        Capture->ShowOnlyActorComponents(this, true);
    }
    for (AActor* A : VisibleActors)
    {
        if (IsValid(A))
        {
            Capture->ShowOnlyActorComponents(A, true);
        }
    }
    for (UPrimitiveComponent* C : VisibleComponents)
    {
        if (IsValid(C))
        {
            Capture->ShowOnlyComponent(C);
        }
    }
    if (!VisibleActorTag.IsNone())
    {
        for (TActorIterator<AActor> It(GetWorld()); It; ++It)
        {
            if (It->ActorHasTag(VisibleActorTag))
            {
                Capture->ShowOnlyActorComponents(*It, true);
            }
        }
    }
    if (IsValid(OpacityCapture))
    {
        OpacityCapture->PrimitiveRenderMode = Capture->PrimitiveRenderMode;
        OpacityCapture->ShowOnlyActors = Capture->ShowOnlyActors;
        OpacityCapture->ShowOnlyComponents = Capture->ShowOnlyComponents;
    }
}

/** 运行时生成的粒子 Actor 可直接登记，不需要改透明窗口核心。 */
void ADesktopPetActor::PetAddVisibleActor(AActor* A)
{
    if (!IsValid(A)) return;
    VisibleActors.AddUnique(A);
    // 重复 Add 也收集该 Actor 新增的组件，但不刷新其他 Actor。
    for (UPrimitiveComponent* Component : TInlineComponentArray<UPrimitiveComponent*>(A, true))
    {
        if (!IsValid(Component)) continue;
        UpdatePetCaptureComponent(Capture, Component, true);
        UpdatePetCaptureComponent(OpacityCapture, Component, true);
    }
}

/** 组件级登记适用于一个 Actor 中只有部分组件应显示的情况。 */
void ADesktopPetActor::PetAddVisibleComponent(UPrimitiveComponent* C)
{
    if (!IsValid(C)) return;
    VisibleComponents.AddUnique(C);
    UpdatePetCaptureComponent(Capture, C, true);
    UpdatePetCaptureComponent(OpacityCapture, C, true);
}

void ADesktopPetActor::PetRemoveVisibleComponent(UPrimitiveComponent* Component)
{
    VisibleComponents.Remove(Component);
    if (!Component) return;
    const bool bInclude = IsPetComponentIncluded(*this, Component);
    UpdatePetCaptureComponent(Capture, Component, bInclude);
    UpdatePetCaptureComponent(OpacityCapture, Component, bInclude);
}

/** 通过 Tag 仍被包含的对象，移除时还应由项目删除相应 Tag。 */
void ADesktopPetActor::PetRemoveVisibleActor(AActor* A)
{
    VisibleActors.Remove(A);
    if (!IsValid(A)) return;
    for (UPrimitiveComponent* Component : TInlineComponentArray<UPrimitiveComponent*>(A, true))
    {
        const bool bInclude = IsPetComponentIncluded(*this, Component);
        UpdatePetCaptureComponent(Capture, Component, bInclude);
        UpdatePetCaptureComponent(OpacityCapture, Component, bInclude);
    }
}

/** 使用引擎实际的色调映射/调色链；不用 CPU 近似公式替代定制引擎的后处理。 */
void ADesktopPetActor::ConfigureCapturePipeline()
{
    const FDesktopPetConfig Config = PetGetRuntimeConfig();
    Capture->CaptureSource = SCS_FinalToneCurveHDR;
    Capture->TextureTarget = FinalColorTarget;
    // GI/反射在 ViewExtension 中逐帧继承，不向组件写入持久覆盖标记。
    // 光追仍受项目/RHI 能力控制；此开关仅允许捕获使用已启用的光追。
    Capture->bUseRayTracingIfEnabled = true;
    Capture->CompositeMode = SCCM_Overwrite;
    Capture->bAlwaysPersistRenderingState = true;
    // 大气和雾会填满透明背景；时间性 AA 与独立覆盖率不一致，轮廓继续使用 SSAA。
    Capture->ShowFlags.SetAtmosphere(false);
    Capture->ShowFlags.SetFog(false);
    Capture->ShowFlags.SetVolumetricFog(false);
    Capture->ShowFlags.SetMotionBlur(false);
    Capture->ShowFlags.SetTemporalAA(false);
    Capture->ShowFlags.SetAntiAliasing(false);
    Capture->ShowFlags.SetPostProcessing(true);
    Capture->ShowFlags.SetTonemapper(true);
    Capture->ShowFlags.SetEyeAdaptation(true);
    Capture->ShowFlags.SetBloom(true);
    Capture->ShowFlags.SetScreenSpaceReflections(true);
    Capture->ShowFlags.SetParticles(true);
    Capture->ShowFlags.SetNiagara(true);
    Capture->ShowFlags.SetTranslucency(Config.bCaptureTranslucency);
    Capture->ShowFlags.SetSeparateTranslucency(Config.bCaptureTranslucency);
}

/** 每帧跟随主相机，可支持项目动画、相机移动、FOV/正交宽度和显示白名单动态变化。 */
void ADesktopPetActor::SyncOpacityCapture()
{
    OpacityCapture->SetWorldTransform(Capture->GetComponentTransform());
    OpacityCapture->ProjectionType = Capture->ProjectionType;
    OpacityCapture->FOVAngle = Capture->FOVAngle;
    OpacityCapture->OrthoWidth = Capture->OrthoWidth;
    OpacityCapture->bAutoCalculateOrthoPlanes = Capture->bAutoCalculateOrthoPlanes;
    OpacityCapture->AutoPlaneShift = Capture->AutoPlaneShift;
    OpacityCapture->bUpdateOrthoPlanes = Capture->bUpdateOrthoPlanes;
    OpacityCapture->bUseCameraHeightAsViewTarget = Capture->bUseCameraHeightAsViewTarget;
    OpacityCapture->bUseCustomProjectionMatrix = Capture->bUseCustomProjectionMatrix;
    OpacityCapture->CustomProjectionMatrix = Capture->CustomProjectionMatrix;
    OpacityCapture->bOverride_CustomNearClippingPlane = Capture->bOverride_CustomNearClippingPlane;
    OpacityCapture->CustomNearClippingPlane = Capture->CustomNearClippingPlane;
    OpacityCapture->bEnableClipPlane = Capture->bEnableClipPlane;
    OpacityCapture->ClipPlaneBase = Capture->ClipPlaneBase;
    OpacityCapture->ClipPlaneNormal = Capture->ClipPlaneNormal;
    OpacityCapture->PrimitiveRenderMode = Capture->PrimitiveRenderMode;
    OpacityCapture->ShowOnlyActors = Capture->ShowOnlyActors;
    OpacityCapture->ShowOnlyComponents = Capture->ShowOnlyComponents;
    OpacityCapture->HiddenActors = Capture->HiddenActors;
    OpacityCapture->HiddenComponents = Capture->HiddenComponents;
    OpacityCapture->LODDistanceFactor = Capture->LODDistanceFactor;
    OpacityCapture->MaxViewDistanceOverride = Capture->MaxViewDistanceOverride;
    OpacityCapture->ShowFlags = Capture->ShowFlags;
    // 颜色来自主捕获；覆盖率通道不消费灯光颜色，避免为它重复构建虚拟阴影缓存。
    OpacityCapture->ShowFlags.SetLighting(false);
    OpacityCapture->ShowFlags.SetDynamicShadows(false);
    OpacityCapture->bUseRayTracingIfEnabled = false;
    OpacityCapture->ShowFlags.SetEyeAdaptation(false);
    OpacityCapture->ShowFlags.SetBloom(false);
    OpacityCapture->ShowFlags.SetScreenSpaceReflections(false);
    OpacityCapture->TextureTarget = SceneTarget;
    OpacityCapture->CaptureSource = SCS_SceneColorHDR;
    OpacityCapture->CompositeMode = SCCM_Overwrite;
    OpacityCapture->bAlwaysPersistRenderingState = true;
    // 覆盖率不需要色调映射；同一份后处理参数仍供投影和材质相关路径使用。
    OpacityCapture->PostProcessSettings = Capture->PostProcessSettings;
    OpacityCapture->PostProcessBlendWeight = 1.f;
    OpacityCapture->PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
    OpacityCapture->PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
    OpacityCapture->PostProcessSettings.bOverride_ReflectionMethod = true;
    OpacityCapture->PostProcessSettings.ReflectionMethod = EReflectionMethod::None;
}
