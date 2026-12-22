#include "JJAnimReviewTargetMode.h"
#include "JJAnimReviewTargetPanel.h"
#include "AssetEditorModeManager.h"
#include "EditorViewportClient.h"
#include "IPersonaPreviewScene.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "Engine/Engine.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UnrealWidget.h"
#include "HitProxies.h"

struct HJJReviewTargetProxy : public HHitProxy
{
    DECLARE_HIT_PROXY();

    explicit HJJReviewTargetProxy(int32 InIndex)
        : HHitProxy(HPP_World)
        , Index(InIndex)
    {
    }

    int32 Index;
};

IMPLEMENT_HIT_PROXY(HJJReviewTargetProxy, HHitProxy);

const FEditorModeID FJJReviewTargetMode::ID(TEXT("JJAnimReview.TargetMode"));

IPersonaPreviewScene& FJJReviewTargetMode::GetAnimPreviewScene() const
{
    return *static_cast<IPersonaPreviewScene*>(static_cast<FAssetEditorModeManager*>(GetModeManager())->GetPreviewScene());
}

SJJAnimReviewTargetPanel* FJJReviewTargetMode::Panel() const
{
    if (!GetModeManager() || !static_cast<FAssetEditorModeManager*>(GetModeManager())->GetPreviewScene())
    {
        return nullptr;
    }
    return SJJAnimReviewTargetPanel::Find(GetAnimPreviewScene());
}

bool FJJReviewTargetMode::UsesTransformWidget() const
{
    FTransform Transform;
    FVector Size;
    const auto* Session = Panel();
    return Session && Session->GetWorldBox(Session->GetSelected(), Transform, Size);
}

bool FJJReviewTargetMode::UsesTransformWidget(UE::Widget::EWidgetMode Mode) const
{
    return UsesTransformWidget() && (Mode == UE::Widget::WM_Translate || Mode == UE::Widget::WM_Rotate || Mode == UE::Widget::WM_Scale);
}

bool FJJReviewTargetMode::ShouldDrawWidget() const
{
    return UsesTransformWidget();
}

bool FJJReviewTargetMode::AllowWidgetMove()
{
    return UsesTransformWidget();
}

bool FJJReviewTargetMode::CanCycleWidgetMode() const
{
    return true;
}

FVector FJJReviewTargetMode::GetWidgetLocation() const
{
    FTransform Transform;
    FVector Size;
    const auto* Session = Panel();
    if (Session && Session->GetWorldBox(Session->GetSelected(), Transform, Size))
    {
        return Transform.GetLocation();
    }
    return FVector::ZeroVector;
}

bool FJJReviewTargetMode::GetCustomDrawingCoordinateSystem(FMatrix& Matrix, void* Data)
{
    FTransform Transform;
    FVector Size;
    const auto* Session = Panel();
    if (!Session || !Session->GetWorldBox(Session->GetSelected(), Transform, Size))
    {
        return false;
    }
    Matrix = Transform.ToMatrixNoScale().RemoveTranslation();
    return true;
}

bool FJJReviewTargetMode::GetCustomInputCoordinateSystem(FMatrix& Matrix, void* Data)
{
    return GetCustomDrawingCoordinateSystem(Matrix, Data);
}

bool FJJReviewTargetMode::HandleClick(FEditorViewportClient* Client, HHitProxy* Proxy, const FViewportClick& Click)
{
    auto* Session = Panel();
    if (Session && Proxy && Proxy->IsA(HJJReviewTargetProxy::StaticGetType()))
    {
        Session->Select(static_cast<HJJReviewTargetProxy*>(Proxy)->Index);
        return true;
    }
    return false;
}

void FJJReviewTargetMode::Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI)
{
    const auto* Session = Panel();
    if (!Session || !GEngine || !GEngine->ConstraintLimitMaterialPrismatic)
    {
        return;
    }
    for (int32 Index = 0; Index < Session->BoxCount(); ++Index)
    {
        FTransform Transform;
        FVector Size;
        if (Session->GetWorldBox(Index, Transform, Size))
        {
            PDI->SetHitProxy(new HJJReviewTargetProxy(Index));
            DrawBox(PDI, Transform.ToMatrixNoScale(), Size * 0.5,
                GEngine->ConstraintLimitMaterialPrismatic->GetRenderProxy(), SDPG_World);
            PDI->SetHitProxy(nullptr);
        }
    }
}

bool FJJReviewTargetMode::BeginTransform(const FGizmoState& State)
{
    auto* Session = Panel();
    return Session && Session->StartDrag(false);
}

bool FJJReviewTargetMode::EndTransform(const FGizmoState& State)
{
    auto* Session = Panel();
    return Session && Session->EndDrag();
}

bool FJJReviewTargetMode::StartTracking(FEditorViewportClient* Client, FViewport* Viewport)
{
    auto* Session = Panel();
    return Session && Client->GetCurrentWidgetAxis() != EAxisList::None && Session->StartDrag(true);
}

bool FJJReviewTargetMode::EndTracking(FEditorViewportClient* Client, FViewport* Viewport)
{
    auto* Session = Panel();
    return Session && Session->EndDrag();
}

bool FJJReviewTargetMode::InputDelta(FEditorViewportClient* Client, FViewport* Viewport, FVector& Drag, FRotator& Rot, FVector& Scale)
{
    auto* Session = Panel();
    return Session && Session->Drag(Drag, Rot, Scale);
}

void FJJReviewTargetMode::Exit()
{
    if (auto* Session = Panel())
    {
        Session->EndDrag();
    }
    IPersonaEditMode::Exit();
}

