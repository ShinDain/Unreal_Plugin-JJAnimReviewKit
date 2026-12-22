#pragma once

#include "IPersonaEditMode.h"

class SJJAnimReviewTargetPanel;

class FJJReviewTargetMode : public IPersonaEditMode
{
public:
    static const FEditorModeID ID;
    virtual IPersonaPreviewScene& GetAnimPreviewScene() const override;
    virtual bool UsesTransformWidget() const override;
    virtual bool UsesTransformWidget(UE::Widget::EWidgetMode Mode) const override;
    virtual bool ShouldDrawWidget() const override;
    virtual bool AllowWidgetMove() override;
    virtual bool CanCycleWidgetMode() const override;
    virtual FVector GetWidgetLocation() const override;
    virtual bool GetCustomDrawingCoordinateSystem(FMatrix& Matrix, void* Data) override;
    virtual bool GetCustomInputCoordinateSystem(FMatrix& Matrix, void* Data) override;
    virtual bool HandleClick(FEditorViewportClient* Client, HHitProxy* Proxy, const FViewportClick& Click) override;
    virtual void Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI) override;
    virtual bool BeginTransform(const FGizmoState& State) override;
    virtual bool EndTransform(const FGizmoState& State) override;
    virtual bool StartTracking(FEditorViewportClient* Client, FViewport* Viewport) override;
    virtual bool EndTracking(FEditorViewportClient* Client, FViewport* Viewport) override;
    virtual bool InputDelta(FEditorViewportClient* Client, FViewport* Viewport, FVector& Drag, FRotator& Rot, FVector& Scale) override;
    virtual void Exit() override;

private:
    SJJAnimReviewTargetPanel* Panel() const;
};
