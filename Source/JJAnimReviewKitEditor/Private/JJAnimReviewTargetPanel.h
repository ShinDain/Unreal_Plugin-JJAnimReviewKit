#pragma once

#include "JJAnimReviewTargets.h"
#include "JJAnimReviewWeaponTypes.h"
#include "Components/LineBatchComponent.h"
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
class UMeshComponent;
class UTextRenderComponent;
class UAnimSingleNodeInstance;
class UPoseableMeshComponent;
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
    int32 PartnerCount() const;
    bool HasPartnerSelection() const;
    void SelectPartner(int32 Index);
    bool GetWorldPartner(int32 Index, FTransform& Transform) const;
    bool GetSelectedTransform(FTransform& Transform) const;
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
    void ResetWeaponDisplays(bool bAutomaticOnly = false);
    void RefreshAutomaticWeapons();
    void Draw();
    void UpdateWeaponTransforms();

    FJJReviewBox* SelectedBox();
    FJJReviewAnchor DisplayedAnchor();
    FString UniqueName(const FString& Base) const;
    bool Edit(const TFunction<void(FJJReviewTargets&)>& Operation, bool* bUnchanged = nullptr);
    void PlaceInFrontOfMe(FJJReviewVector& Location, FJJReviewVector& Rotation) const;
    TArray<FString> PlacementWarnings;
    void AddBox(bool bDuplicate);
    void RemoveBox();
    void ChangeAnchor(const FJJReviewAnchor& Anchor);
    void AddRule(const FString& Kind);
    void EditRule(int32 Index, const TFunction<void(FJJReviewBoxRule&)>& Operation);
    TArray<FString> SocketNames(const FString& WeaponPath) const;

    bool LiveFrame(const FJJReviewResolvedTargets& Targets, FJJReviewPoseData& Pose,
        FJJReviewSceneFrame& Frame, FTransform& Basis) const;
    bool ResolveAnchorWorld(const FJJReviewResolvedTargets& Targets, int32 Index, FTransform& Transform) const;
    bool SolvePartnerWorld(FJJReviewTargets& Draft, int32 Index, const FTransform& World);
    void PreserveScenePlacement(FJJReviewTargets& Draft, const FString& EditedPartner);
    void ChangePartner(const TFunction<void(FJJReviewPartner&)>& Operation, bool bPreserveWorld);
    void AddPartner(bool bDuplicate);
    void RemovePartner();
    void AddDistanceRules();
    void EditDistanceRule(int32 Index, const TFunction<void(FJJReviewDistanceRule&)>& Operation);
    TArray<FString> PartnerSockets(const FJJReviewResolvedPartner& Partner) const;
    TArray<FString> PartnerBones(int32 Index) const;
    void BuildPartnerRows();
    void BuildPartnerAnchorRows(const TSharedRef<SVerticalBox>& Details, const FJJReviewAnchor& Anchor);
    void ResolvePartnerDisplays();
    void ResetPartnerDisplays();
    void DrawPartners(const FJJReviewPoseData& Pose, const FJJReviewSceneFrame& Frame, const FTransform& Basis, bool bValid);
    int32 SelectedPartner = INDEX_NONE;
    FJJReviewPartnerCache PartnerCache;
    struct FPartnerDisplay
    {
        TStrongObjectPtr<UPoseableMeshComponent> Component;
        TStrongObjectPtr<UTextRenderComponent> Label;
        TArray<int32> Mapping;
        TArray<int32> Parents;
        TArray<FTransform> ComponentPose;
    };
    TArray<FPartnerDisplay> PartnerDisplays;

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
        FName Bone;
        FTransform Local = FTransform::Identity;
        FString MeshPath;
        TStrongObjectPtr<UMeshComponent> Component;
    };
    TArray<FWeaponDisplay> Weapons;
    TArray<FWeaponDisplay> AutomaticWeapons;
    TArray<FJJReviewWeapon> WeaponSettings;
    TSet<FString> ReportedWeaponMeshes;
    bool bShowWeapons = true;
    bool bDrawingRegistered = false;
};
