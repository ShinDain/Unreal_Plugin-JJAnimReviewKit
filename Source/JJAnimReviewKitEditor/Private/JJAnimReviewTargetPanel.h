#pragma once

#include "JJAnimReviewTargets.h"
#include "EditorUndoClient.h"
#include "Widgets/SCompoundWidget.h"
#include "Containers/Ticker.h"
#include "UObject/StrongObjectPtr.h"
#include "JJAnimReviewTargetPanel.generated.h"

class IAnimationEditor;
class IPersonaPreviewScene;
class UAnimSequence;
class UDebugSkelMeshComponent;
class USkeletalMesh;
class ULineBatchComponent;
class UMeshComponent;
class UTextRenderComponent;
class UAnimSingleNodeInstance;
class SVerticalBox;
class SScrollBox;
class FScopedTransaction;

UCLASS(Transient)
class UJJReviewTargetState : public UObject
{
    GENERATED_BODY()

public:
    UPROPERTY()
    FJJReviewTargets Targets;
};

class SJJAnimReviewTargetPanel : public SCompoundWidget, public FEditorUndoClient
{
public:
    SLATE_BEGIN_ARGS(SJJAnimReviewTargetPanel)
    {
    }
        SLATE_ARGUMENT(TWeakPtr<IAnimationEditor>, Editor)
        SLATE_ARGUMENT(TFunction<TArray<FName>()>, SelectedBones)
        SLATE_ARGUMENT(TFunction<FIntPoint()>, SelectedRange)
        SLATE_ARGUMENT(TFunction<double()>, ForwardYaw)
        SLATE_ARGUMENT(TFunction<void(const FString&)>, Status)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    virtual ~SJJAnimReviewTargetPanel() override;

    void Reload(bool bExplicit);
    void AnimationChanged();
    void MeshChanged();
    void Close();

    virtual void PostUndo(bool bSuccess) override;
    virtual void PostRedo(bool bSuccess) override;

    static SJJAnimReviewTargetPanel* Find(IPersonaPreviewScene& Scene);
    int32 GetSelected() const;
    void Select(int32 Index);
    bool GetWorldBox(int32 Index, FTransform& Transform, FVector& Size) const;
    int32 BoxCount() const;
    bool StartDrag(bool bLegacy);
    bool EndDrag();
    bool Drag(const FVector& Translation, const FRotator& Rotation, const FVector& Scale);

private:
    TSharedPtr<IPersonaPreviewScene> Scene() const;
    UAnimSequence* Animation() const;
    UDebugSkelMeshComponent* Mesh() const;
    bool AnchorWorld(int32 Index, FTransform& Transform) const;
    FTransform FloorBasis() const;
    int32 CurrentFrame() const;

    void ToggleMode();
    bool ModeActive() const;
    void StopMode();
    void ScheduleSave();
    bool DeferredSave(float Delta);
    void FlushSave();
    void Notify(const FString& Message) const;
    void Changed();
    void RebuildRows();
    void Resolve();
    void ResetDrawing();
    void Draw();
    void UpdateWeaponTransforms();

    FJJReviewBox* SelectedBox();
    FJJReviewAnchor DisplayedAnchor();
    FString UniqueName(const FString& Base) const;
    bool Edit(const TFunction<void(FJJReviewTargets&)>& Operation);
    void AddBox(bool bDuplicate);
    void RemoveBox();
    void ChangeAnchor(const FJJReviewAnchor& Anchor);
    void AddRule(const FString& Kind);
    void EditRule(int32 Index, const TFunction<void(FJJReviewBoxRule&)>& Operation);
    TArray<FString> SocketNames(const FString& WeaponPath) const;

    TWeakPtr<IAnimationEditor> Editor;
    TWeakPtr<IPersonaPreviewScene> BoundScene;
    TFunction<TArray<FName>()> GetSelectedBones;
    TFunction<FIntPoint()> GetSelectedRange;
    TFunction<double()> GetForwardYaw;
    TFunction<void(const FString&)> SetStatus;
    TStrongObjectPtr<UJJReviewTargetState> State;
    FString CurrentAsset;
    FJJReviewTargets Saved;
    FJJReviewTargets Presented;
    TOptional<FTransform> PendingAnchorWorld;
    TOptional<FJJReviewAnchor> PendingWeapon;
    FJJReviewResolvedTargets Resolved;
    FJJReviewPoseData CachedPose;
    TSharedPtr<SVerticalBox> Rows;
    TSharedPtr<SScrollBox> DetailsScroll;
    int32 Selected = INDEX_NONE;
    bool bLoaded = false;
    bool bClosed = false;
    bool bDragging = false;
    bool bResume = false;
    bool bSavePending = false;
    FTSTicker::FDelegateHandle SaveHandle;
    TUniquePtr<FScopedTransaction> LegacyTransaction;
    TWeakObjectPtr<UAnimSingleNodeInstance> PausedInstance;
    TStrongObjectPtr<ULineBatchComponent> Lines;
    TArray<TStrongObjectPtr<UTextRenderComponent>> Labels;
    struct FWeaponDisplay
    {
        int32 BoxIndex = INDEX_NONE;
        TStrongObjectPtr<UMeshComponent> Component;
    };
    TArray<FWeaponDisplay> Weapons;
};
