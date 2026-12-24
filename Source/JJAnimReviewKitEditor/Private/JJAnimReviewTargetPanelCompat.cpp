#include "JJAnimReviewTargetPanel.h"
#include "JJAnimReviewTargetMode.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewService.h"
#include "IAnimationEditor.h"
#include "IPersonaToolkit.h"
#include "IPersonaPreviewScene.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Components/LineBatchComponent.h"
#include "Components/MeshComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "InputRouter.h"
#include "ScopedTransaction.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "AssetRegistry/AssetData.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SBox.h"
#include "Framework/Application/SlateApplication.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace JJAnimReviewTargetPanelCompatPrivate
{
    TMap<IPersonaPreviewScene*, SJJAnimReviewTargetPanel*> Panels;

    FText Text(const FString& Value)
    {
        return FText::FromString(Value);
    }

    TSharedRef<SWidget> Button(const FString& Label, TFunction<void()> Action)
    {
        return SNew(SButton).Text(Text(Label)).OnClicked_Lambda([Action = MoveTemp(Action)]()
        {
            Action();
            return FReply::Handled();
        });
    }

    TSharedRef<SWidget> Choice(const FString& Selected, const TArray<FString>& Options, TFunction<void(const FString&)> Action)
    {
        auto List = SNew(SVerticalBox);
        for (const FString& Option : Options)
        {
            List->AddSlot().AutoHeight()
            [
                Button(Option.IsEmpty() ? TEXT("(없음)") : Option, [Action, Option]()
                {
                    FSlateApplication::Get().DismissAllMenus();
                    Action(Option);
                })
            ];
        }
        return SNew(SComboButton)
            .ButtonContent()
            [
                SNew(STextBlock).Text(Text(Selected))
            ]
            .MenuContent()
            [
                SNew(SBox).MaxDesiredHeight(300)
                [
                    SNew(SScrollBox)
                    + SScrollBox::Slot()
                    [
                        List
                    ]
                ]
            ];
    }

    TSharedRef<SWidget> Number(double Value, double Min, double Max, TFunction<void(double)> Action)
    {
        return SNew(SSpinBox<double>).Value(Value).MinValue(Min).MaxValue(Max)
            .EnableSlider(false)
            .OnValueCommitted_Lambda([Action = MoveTemp(Action)](double NewValue, ETextCommit::Type)
            {
                if (FMath::IsFinite(NewValue))
                {
                    Action(NewValue);
                }
            });
    }

    void SetOffset(FJJReviewBox& Box, const FTransform& World, const FTransform& Anchor)
    {
        const FTransform Local = World.GetRelativeTransform(Anchor);
        const FRotator Rotation = Local.Rotator();
        Box.LocationCm = JJAnimReviewTargets::Vector(Local.GetLocation());
        Box.RotationDegrees = JJAnimReviewTargets::Vector(FVector(Rotation.Roll, Rotation.Pitch, Rotation.Yaw));
    }
}

void SJJAnimReviewTargetPanel::Construct(const FArguments& Args)
{
    Editor = Args._Editor;
    GetSelectedBones = Args._SelectedBones;
    GetSelectedRange = Args._SelectedRange;
    GetForwardYaw = Args._ForwardYaw;
    SetStatus = Args._Status;
    ChildSlot
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SCheckBox)
            .Visibility_Lambda([this]()
            {
                return WeaponSettings.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
            })
            .IsChecked_Lambda([this]()
            {
                return bShowWeapons ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
            })
            .OnCheckStateChanged_Lambda([this](ECheckBoxState Checked)
            {
                bShowWeapons = Checked == ECheckBoxState::Checked;
                RefreshAutomaticWeapons();
            })
            [
                SNew(STextBlock).Text(FText::FromString(TEXT("무기 표시")))
            ]
        ]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SExpandableArea).InitiallyCollapsed(true)
            .HeaderContent()
            [
                SNew(STextBlock).Text(FText::FromString(TEXT("상호작용 대상")))
            ]
            .BodyContent()
            [
                SAssignNew(Rows, SVerticalBox)
            ]
        ]
    ];
    if (const auto Preview = Scene())
    {
        BoundScene = Preview;
        JJAnimReviewTargetPanelCompatPrivate::Panels.Add(Preview.Get(), this);
    }
    if (GEditor)
    {
        GEditor->RegisterForUndo(this);
    }
}

SJJAnimReviewTargetPanel::~SJJAnimReviewTargetPanel()
{
    Close();
}

void SJJAnimReviewTargetPanel::Close()
{
    if (bClosed)
    {
        return;
    }
    StopMode();
    FlushSave();
    PlacementWarnings.Reset();
    ResetDrawing();
    if (const auto Preview = BoundScene.Pin())
    {
        JJAnimReviewTargetPanelCompatPrivate::Panels.Remove(Preview.Get());
    }
    else
    {
        for (auto It = JJAnimReviewTargetPanelCompatPrivate::Panels.CreateIterator(); It; ++It)
        {
            if (It.Value() == this)
            {
                It.RemoveCurrent();
            }
        }
    }
    if (GEditor)
    {
        GEditor->UnregisterForUndo(this);
    }
    bClosed = true;
}

SJJAnimReviewTargetPanel* SJJAnimReviewTargetPanel::Find(IPersonaPreviewScene& Preview)
{
    return JJAnimReviewTargetPanelCompatPrivate::Panels.FindRef(&Preview);
}

TSharedPtr<IPersonaPreviewScene> SJJAnimReviewTargetPanel::Scene() const
{
    const auto Pinned = Editor.Pin();
    if (!Pinned)
    {
        return nullptr;
    }
    return Pinned->GetPersonaToolkit()->GetPreviewScene();
}

UAnimSequence* SJJAnimReviewTargetPanel::Animation() const
{
    const auto Preview = Scene();
    return Preview ? Cast<UAnimSequence>(Preview->GetPreviewAnimationAsset()) : nullptr;
}

UDebugSkelMeshComponent* SJJAnimReviewTargetPanel::Mesh() const
{
    const auto Preview = Scene();
    return Preview ? Preview->GetPreviewMeshComponent() : nullptr;
}

void SJJAnimReviewTargetPanel::Notify(const FString& Message) const
{
    if (SetStatus)
    {
        SetStatus(Message);
    }
}

void SJJAnimReviewTargetPanel::Reload(bool bExplicit)
{
    if (bClosed)
    {
        return;
    }
    StopMode();
    if (bExplicit && bLoaded && State.IsValid() && !JJAnimReviewTargets::Equal(Saved, State->Targets))
    {
        if (FMessageDialog::Open(EAppMsgType::YesNo,
            FText::FromString(TEXT("저장되지 않은 대상 배치를 버리고 새로고침할까요?"))) != EAppReturnType::Yes)
        {
            return;
        }
    }
    if (SaveHandle.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(SaveHandle);
        SaveHandle.Reset();
    }
    bSavePending = false;
    PlacementWarnings.Reset();
    ResetDrawing();
    State.Reset(NewObject<UJJReviewTargetState>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
    CachedPose = FJJReviewPoseData();
    PartnerCache.Reset();
    SelectedPartner = INDEX_NONE;
    Saved = FJJReviewTargets();
    Selected = INDEX_NONE;
    PendingAnchorWorld.Reset();
    PendingWeapon.Reset();
    DetailsScroll.Reset();
    FString Error;
    UAnimSequence* Anim = Animation();
    CurrentAsset = Anim ? Anim->GetPathName() : FString();
    bLoaded = Anim && JJAnimReviewService::ReadTargets(CurrentAsset, State->Targets, Error);
    if (bLoaded)
    {
        Saved = State->Targets;
        TArray<double> Times;
        if (!JJAnimReviewEngineCompat::GetSourceTimes(Anim, Times, Error)
            || !JJAnimReviewEngineCompat::Sample(Anim, Times, CachedPose, Error))
        {
            CachedPose = FJJReviewPoseData();
            Notify(Error);
        }
        Selected = State->Targets.Boxes.IsEmpty() ? INDEX_NONE : 0;
        if (Selected == INDEX_NONE && !State->Targets.Partners.IsEmpty())
        {
            SelectedPartner = 0;
        }
    }
    else
    {
        Notify(Error.IsEmpty() ? TEXT("AnimSequence를 여세요.") : Error);
    }
    WeaponSettings.Reset();
    if (Anim)
    {
        FString WeaponError;
        if (JJAnimReviewEngineCompat::LoadWeaponSettings(WeaponSettings, WeaponError))
        {
            JJAnimReviewEngineCompat::FilterWeaponSettings(Anim, CurrentAsset, WeaponSettings);
        }
        else
        {
            Notify(TEXT("무기 설정을 읽을 수 없습니다. ") + WeaponError);
        }
    }
    Resolve();
    RebuildRows();
}

void SJJAnimReviewTargetPanel::AnimationChanged()
{
    const auto* Anim = Animation();
    if ((Anim ? Anim->GetPathName() : FString()) == CurrentAsset)
    {
        return;
    }
    StopMode();
    FlushSave();
    Reload(false);
}

void SJJAnimReviewTargetPanel::MeshChanged()
{
    StopMode();
    PendingWeapon.Reset();
    Resolve();
    RebuildRows();
}

bool SJJAnimReviewTargetPanel::ModeActive() const
{
    const auto Pinned = Editor.Pin();
    return Pinned && Pinned->GetEditorModeManager().IsModeActive(FJJReviewTargetMode::ID);
}

void SJJAnimReviewTargetPanel::ToggleMode()
{
    if (ModeActive())
    {
        StopMode();
    }
    else if (bLoaded)
    {
        if (const auto Pinned = Editor.Pin())
        {
            Pinned->GetEditorModeManager().ActivateMode(FJJReviewTargetMode::ID);
        }
    }
}

void SJJAnimReviewTargetPanel::StopMode()
{
    if (const auto Pinned = Editor.Pin(); Pinned && ModeActive())
    {
        auto& Manager = Pinned->GetEditorModeManager();
        if (bDragging && !LegacyTransaction)
        {
            if (auto* Context = Manager.GetInteractiveToolsContext(); Context && Context->InputRouter)
            {
                // Finish the engine-owned transaction before a forced flush or session change.
                Context->InputRouter->ForceTerminateAll();
            }
        }
        EndDrag();
        Manager.DeactivateMode(FJJReviewTargetMode::ID);
        Manager.ActivateDefaultMode();
        return;
    }
    EndDrag();
}

void SJJAnimReviewTargetPanel::ScheduleSave()
{
    if (bClosed)
    {
        return;
    }
    bSavePending = true;
    if (!SaveHandle.IsValid())
    {
        SaveHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SJJAnimReviewTargetPanel::DeferredSave));
    }
}

bool SJJAnimReviewTargetPanel::DeferredSave(float Delta)
{
    if (bDragging)
    {
        return true;
    }
    SaveHandle.Reset();
    if (State.IsValid() && !JJAnimReviewTargets::Equal(State->Targets, Presented))
    {
        Resolve();
        RebuildRows();
    }
    FlushSave();
    return false;
}

void SJJAnimReviewTargetPanel::FlushSave()
{
    if (SaveHandle.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(SaveHandle);
        SaveHandle.Reset();
    }
    if (!bSavePending || bDragging || !bLoaded || !State.IsValid())
    {
        PlacementWarnings.Reset();
        return;
    }
    bSavePending = false;
    if (JJAnimReviewTargets::Equal(Saved, State->Targets))
    {
        PlacementWarnings.Reset();
        return;
    }
    FString Error;
    FString Message;
    if (JJAnimReviewService::SaveTargets(State->Targets.Asset, Saved, State->Targets, Error))
    {
        Saved = State->Targets;
        Message = TEXT("대상 배치를 저장했습니다.");
    }
    else
    {
        Message = TEXT("대상 저장 실패: ") + Error;
    }
    for (const FString& Warning : PlacementWarnings)
    {
        Message += TEXT("\n") + Warning;
    }
    PlacementWarnings.Reset();
    Notify(Message);
}

void SJJAnimReviewTargetPanel::PostUndo(bool bSuccess)
{
    if (bSuccess && bLoaded && State.IsValid() && !bClosed && !JJAnimReviewTargets::Equal(Presented, State->Targets))
    {
        if (!State->Targets.Partners.IsValidIndex(SelectedPartner))
        {
            SelectedPartner = INDEX_NONE;
        }
        if (SelectedPartner == INDEX_NONE && !State->Targets.Boxes.IsValidIndex(Selected))
        {
            Selected = State->Targets.Boxes.IsEmpty() ? INDEX_NONE : 0;
            if (Selected == INDEX_NONE && !State->Targets.Partners.IsEmpty())
            {
                SelectedPartner = 0;
            }
            DetailsScroll.Reset();
        }
        else if (Selected != INDEX_NONE && Presented.Boxes.Num() != State->Targets.Boxes.Num()
            && (!Presented.Boxes.IsValidIndex(Selected)
                || Presented.Boxes[Selected].Name != State->Targets.Boxes[Selected].Name))
        {
            DetailsScroll.Reset();
        }

        PendingAnchorWorld.Reset();
        PendingWeapon.Reset();
        Changed();
    }
}

void SJJAnimReviewTargetPanel::PostRedo(bool bSuccess)
{
    PostUndo(bSuccess);
}

void SJJAnimReviewTargetPanel::Changed()
{
    Resolve();
    RebuildRows();
    ScheduleSave();
}

bool SJJAnimReviewTargetPanel::Edit(const TFunction<void(FJJReviewTargets&)>& Operation, bool* bUnchanged)
{
    if (bUnchanged)
    {
        *bUnchanged = false;
    }
    if (!bLoaded || bDragging || !State.IsValid())
    {
        PlacementWarnings.Reset();
        return false;
    }
    FJJReviewTargets Next = State->Targets;
    Operation(Next);
    FString Error;
    if (!JJAnimReviewTargets::ValidateTargets(Next, Next.Asset, Error))
    {
        PlacementWarnings.Reset();
        Notify(Error);
        RebuildRows();
        return false;
    }
    if (JJAnimReviewTargets::Equal(Next, State->Targets))
    {
        PlacementWarnings.Reset();
        if (bUnchanged)
        {
            *bUnchanged = true;
        }
        return false;
    }
    const FScopedTransaction Transaction(FText::FromString(TEXT("상호작용 대상 수정")));
    State->Modify();
    State->Targets = MoveTemp(Next);
    Changed();
    return true;
}

FTransform SJJAnimReviewTargetPanel::FloorBasis() const
{
    UDebugSkelMeshComponent* Preview = Mesh();
    if (!Preview)
    {
        return FTransform::Identity;
    }
    FTransform Basis = JJAnimReviewEngineCompat::PreviewGhostBasis(Preview);
    FTransform RawRoot;
    FTransform LockedRoot;
    if (Preview->GetSingleNodeInstance() && JJAnimReviewEngineCompat::GhostRootLock(Preview,
        CachedPose, Preview->GetSingleNodeInstance()->GetCurrentTime(), RawRoot, LockedRoot))
    {
        Basis = JJAnimReviewNotes::RebaseRoot(FTransform::Identity, RawRoot, LockedRoot) * Basis;
    }
    return Basis;
}

bool SJJAnimReviewTargetPanel::AnchorWorld(int32 Index, FTransform& Transform) const
{
    UDebugSkelMeshComponent* Preview = Mesh();
    if (!Preview || !Resolved.Boxes.IsValidIndex(Index))
    {
        return false;
    }
    if (!Resolved.Partners.IsEmpty())
    {
        return ResolveAnchorWorld(Resolved, Index, Transform);
    }
    const auto& Box = Resolved.Boxes[Index];
    if (!Box.Error.IsEmpty())
    {
        return false;
    }
    if (Box.Box.Anchor.Kind == TEXT("floor"))
    {
        Transform = FloorBasis();
        return true;
    }
    const int32 Bone = Preview->GetBoneIndex(Box.Bone);
    if (Bone == INDEX_NONE)
    {
        return false;
    }
    Transform = Box.Local * Preview->GetBoneTransform(Bone);
    return true;
}

int32 SJJAnimReviewTargetPanel::CurrentFrame() const
{
    const auto* Anim = Animation();
    const auto* Preview = Mesh();
    if (!Anim || !Preview || !Preview->GetSingleNodeInstance())
    {
        return 0;
    }
    return FMath::RoundToInt(Preview->GetSingleNodeInstance()->GetCurrentTime() * Anim->GetSamplingFrameRate().AsDecimal());
}

int32 SJJAnimReviewTargetPanel::GetSelected() const
{
    return Selected;
}

int32 SJJAnimReviewTargetPanel::BoxCount() const
{
    return bLoaded && State.IsValid() ? State->Targets.Boxes.Num() : 0;
}

void SJJAnimReviewTargetPanel::Select(int32 Index)
{
    if (State.IsValid() && State->Targets.Boxes.IsValidIndex(Index))
    {
        PendingAnchorWorld.Reset();
        if (Selected != Index)
        {
            PendingWeapon.Reset();
            DetailsScroll.Reset();
        }

        Selected = Index;
        SelectedPartner = INDEX_NONE;
        RebuildRows();
        Draw();
        if (const auto Preview = Scene())
        {
            Preview->InvalidateViews();
        }
    }
}

bool SJJAnimReviewTargetPanel::GetWorldBox(int32 Index, FTransform& Transform, FVector& Size) const
{
    FTransform Anchor;
    if (!bLoaded || !State.IsValid() || !State->Targets.Boxes.IsValidIndex(Index) || !AnchorWorld(Index, Anchor))
    {
        return false;
    }
    const auto& Box = State->Targets.Boxes[Index];
    Transform = JJAnimReviewTargets::BoxTransform(Box, Anchor);
    Size = JJAnimReviewTargets::Vector(Box.SizeCm);
    return true;
}

bool SJJAnimReviewTargetPanel::StartDrag(bool bLegacy)
{
    if (bDragging)
    {
        return true;
    }
    FTransform Transform;
    if (!GetSelectedTransform(Transform))
    {
        return false;
    }
    if (bLegacy)
    {
        LegacyTransaction = MakeUnique<FScopedTransaction>(FText::FromString(TEXT("상호작용 대상 배치")));
    }
    State->Modify();
    bDragging = true;
    if (UDebugSkelMeshComponent* Preview = Mesh())
    {
        PausedInstance = Preview->GetSingleNodeInstance();
        if (PausedInstance.IsValid())
        {
            bResume = PausedInstance->IsPlaying();
            PausedInstance->SetPlaying(false);
        }
    }
    return true;
}

bool SJJAnimReviewTargetPanel::EndDrag()
{
    if (!bDragging)
    {
        return false;
    }
    bDragging = false;
    LegacyTransaction.Reset();
    if (PausedInstance.IsValid())
    {
        PausedInstance->SetPlaying(bResume);
    }
    PausedInstance.Reset();
    bResume = false;
    Presented = State->Targets;
    RebuildRows();
    ScheduleSave();
    return true;
}

bool SJJAnimReviewTargetPanel::Drag(const FVector& Translation, const FRotator& Rotation, const FVector& Scale)
{
    if (!bDragging)
    {
        return false;
    }
    FTransform World;
    if (HasPartnerSelection())
    {
        if (!GetWorldPartner(SelectedPartner, World))
        {
            return false;
        }
        World.AddToTranslation(Translation);
        World.SetRotation((Rotation.Quaternion() * World.GetRotation()).GetNormalized());
        if (SolvePartnerWorld(State->Targets, SelectedPartner, World))
        {
            Resolved.Partners[SelectedPartner].Partner = State->Targets.Partners[SelectedPartner];
            Draw();
        }
        return true;
    }
    FTransform Anchor;
    FVector Size;
    if (!GetWorldBox(Selected, World, Size) || !AnchorWorld(Selected, Anchor))
    {
        return false;
    }
    auto& Box = State->Targets.Boxes[Selected];
    if (!Scale.IsNearlyZero())
    {
        const FVector NewSize = Size * (FVector::OneVector + Scale);
        Box.SizeCm = JJAnimReviewTargets::Vector(FVector(
            FMath::Clamp(NewSize.X, 1.0, 10000.0), FMath::Clamp(NewSize.Y, 1.0, 10000.0), FMath::Clamp(NewSize.Z, 1.0, 10000.0)));
    }
    if (!Translation.IsNearlyZero() || !Rotation.IsNearlyZero())
    {
        World.AddToTranslation(Translation);
        World.SetRotation((Rotation.Quaternion() * World.GetRotation()).GetNormalized());
        JJAnimReviewTargetPanelCompatPrivate::SetOffset(Box, World, Anchor);
    }
    Draw();
    return true;
}

void SJJAnimReviewTargetPanel::ResetDrawing()
{
    ResetPartnerDisplays();
    const auto Preview = BoundScene.Pin();
    if (Preview && bDrawingRegistered)
    {
        Preview->UnregisterOnPostTick(this);
    }
    bDrawingRegistered = false;
    if (Lines.IsValid())
    {
        if (Preview)
        {
            Preview->RemoveComponent(Lines.Get());
        }
        Lines->DestroyComponent();
        Lines.Reset();
    }
    for (auto& Label : Labels)
    {
        if (Preview)
        {
            Preview->RemoveComponent(Label.Get());
        }
        Label->DestroyComponent();
    }
    Labels.Reset();
    ResetWeaponDisplays();
}

void SJJAnimReviewTargetPanel::ResetWeaponDisplays(bool bAutomaticOnly)
{
    const auto Preview = BoundScene.Pin();
    for (auto* Displays : { &AutomaticWeapons, &Weapons })
    {
        if (bAutomaticOnly && Displays == &Weapons)
        {
            continue;
        }
        for (auto& Weapon : *Displays)
        {
            if (Preview)
            {
                Preview->RemoveComponent(Weapon.Component.Get());
            }
            Weapon.Component->DestroyComponent();
        }
        Displays->Reset();
    }
}

void SJJAnimReviewTargetPanel::Resolve()
{
    ResetDrawing();
    Resolved = FJJReviewResolvedTargets();
    if (State.IsValid())
    {
        Presented = State->Targets;
    }
    const auto Preview = Scene();
    UDebugSkelMeshComponent* PreviewMesh = Mesh();
    if (!Preview || !Preview->GetActor() || !PreviewMesh)
    {
        return;
    }
    if (bLoaded && State.IsValid())
    {
        Resolved = JJAnimReviewEngineCompat::ResolveTargets(Animation(), State->Targets,
            PreviewMesh->GetSkeletalMeshAsset(), &PartnerCache);
    }
    if (Resolved.Boxes.IsEmpty() && Resolved.Partners.IsEmpty())
    {
        RefreshAutomaticWeapons();
        return;
    }
    Lines.Reset(NewObject<ULineBatchComponent>(Preview->GetActor(), NAME_None, RF_Transient));
    Lines->SetComponentTickEnabled(false);
    Lines->bSelectable = false;
    Preview->AddComponent(Lines.Get(), FTransform::Identity);
    TSet<FString> Keys;
    for (int32 Index = 0; Index < Resolved.Boxes.Num(); ++Index)
    {
        const auto& Box = Resolved.Boxes[Index];
        auto* Label = NewObject<UTextRenderComponent>(Preview->GetActor(), NAME_None, RF_Transient);
        Label->SetText(FText::FromString(Box.Box.Name));
        Label->SetHorizontalAlignment(EHTA_Center);
        Label->SetWorldSize(8.0f);
        Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Label->SetCastShadow(false);
        Label->bSelectable = false;
        Label->SetComponentTickEnabled(false);
        Labels.Emplace(Label);
        Preview->AddComponent(Label, FTransform::Identity);
        const FString Key = Box.Box.Anchor.Socket.ToString() + TEXT("|") + Box.Box.Anchor.WeaponMesh;
        if (Box.Box.Anchor.Kind == TEXT("weapon") && Box.Error.IsEmpty() && !Keys.Contains(Key))
        {
            if (UMeshComponent* Weapon = JJAnimReviewEngineCompat::CreateTargetWeapon(Box.Box.Anchor.WeaponMesh, Preview->GetActor()))
            {
                Keys.Add(Key);
                auto& Display = Weapons.AddDefaulted_GetRef();
                Display.Bone = Box.Bone;
                Display.Local = Box.WeaponLocal;
                Display.MeshPath = Box.Box.Anchor.WeaponMesh;
                Display.Component.Reset(Weapon);
                Preview->AddComponent(Weapon, FTransform::Identity);
            }
        }
    }
    ResolvePartnerDisplays();
    RefreshAutomaticWeapons();
}

void SJJAnimReviewTargetPanel::RefreshAutomaticWeapons()
{
    // A70: keep box components registered while toggling the tab's automatic display.
    ResetWeaponDisplays(true);
    const auto Preview = BoundScene.Pin();
    UDebugSkelMeshComponent* PreviewMesh = Mesh();
    if (!Preview || !Preview->GetActor() || !PreviewMesh || bClosed)
    {
        return;
    }
    if (bShowWeapons)
    {
        for (const FJJReviewWeapon& Setting : WeaponSettings)
        {
            const FName Bone(*Setting.Bone);
            if (PreviewMesh->GetBoneIndex(Bone) == INDEX_NONE || Weapons.ContainsByPredicate([&](const FWeaponDisplay& Display)
                {
                    return Display.MeshPath == Setting.Mesh && PreviewMesh->GetBoneIndex(Display.Bone) != INDEX_NONE;
                }))
            {
                continue;
            }
            if (UMeshComponent* Weapon = JJAnimReviewEngineCompat::CreateTargetWeapon(Setting.Mesh, Preview->GetActor()))
            {
                auto& Display = AutomaticWeapons.AddDefaulted_GetRef();
                Display.Bone = Bone;
                Display.Local = JJAnimReviewTargets::Offset(Setting.LocationCm, Setting.RotationDegrees);
                Display.Component.Reset(Weapon);
                Preview->AddComponent(Weapon, FTransform::Identity);
            }
            else if (!ReportedWeaponMeshes.Contains(Setting.Mesh))
            {
                ReportedWeaponMeshes.Add(Setting.Mesh);
                Notify(TEXT("무기 메시를 불러올 수 없습니다. ") + Setting.Mesh);
            }
        }
    }

    const bool bNeedsDrawing = Lines.IsValid() || !AutomaticWeapons.IsEmpty();
    if (bNeedsDrawing && !bDrawingRegistered)
    {
        Preview->RegisterOnPostTick(FSimpleDelegate::CreateSP(this, &SJJAnimReviewTargetPanel::Draw));
        bDrawingRegistered = true;
    }
    else if (!bNeedsDrawing && bDrawingRegistered)
    {
        Preview->UnregisterOnPostTick(this);
        bDrawingRegistered = false;
    }
    Draw();
    Preview->InvalidateViews();
}

void SJJAnimReviewTargetPanel::UpdateWeaponTransforms()
{
    UDebugSkelMeshComponent* Preview = Mesh();
    if (!Preview)
    {
        return;
    }
    for (auto* Displays : { &Weapons, &AutomaticWeapons })
    {
        for (auto& Weapon : *Displays)
        {
            const int32 Bone = Preview->GetBoneIndex(Weapon.Bone);
            Weapon.Component->SetVisibility(Bone != INDEX_NONE);
            if (Bone != INDEX_NONE)
            {
                Weapon.Component->SetWorldTransform(Weapon.Local * Preview->GetBoneTransform(Bone));
            }
        }
    }
}

void SJJAnimReviewTargetPanel::Draw()
{
    const auto Preview = BoundScene.Pin();
    UDebugSkelMeshComponent* PreviewMesh = Mesh();
    if (!Preview || !PreviewMesh)
    {
        return;
    }
    if (!Lines.IsValid() || !State.IsValid())
    {
        UpdateWeaponTransforms();
        return;
    }
    Lines->Flush();
    const int32 Frame = CurrentFrame();
    const bool bHasPartners = !Resolved.Partners.IsEmpty();
    FJJReviewPoseData LivePose;
    FJJReviewSceneFrame LiveScene;
    FTransform SceneBasis;
    const bool bSceneValid = bHasPartners && LiveFrame(Resolved, LivePose, LiveScene, SceneBasis);
    for (int32 Index = 0; Index < State->Targets.Boxes.Num(); ++Index)
    {
        FTransform Transform;
        FVector Size;
        bool bValid = false;
        if (bHasPartners)
        {
            FTransform Anchor;
            if (bSceneValid && Resolved.Boxes.IsValidIndex(Index)
                && JJAnimReviewTargets::SceneAnchor(Resolved, Resolved.Boxes[Index], LivePose, LiveScene, Anchor))
            {
                Transform = JJAnimReviewTargets::BoxTransform(State->Targets.Boxes[Index], Anchor * SceneBasis);
                Size = JJAnimReviewTargets::Vector(State->Targets.Boxes[Index].SizeCm);
                bValid = true;
            }
        }
        else
        {
            bValid = GetWorldBox(Index, Transform, Size);
        }
        if (Labels.IsValidIndex(Index))
        {
            Labels[Index]->SetVisibility(bValid);
        }
        if (!bValid)
        {
            continue;
        }
        const FJJReviewBox& Box = State->Targets.Boxes[Index];
        bool bFailed = false;
        for (const auto& Rule : State->Targets.Rules)
        {
            if (Rule.Box != Box.Name || !JJAnimReviewTargets::Applies(Rule, Frame))
            {
                continue;
            }
            for (FName Bone : Rule.Bones)
            {
                const int32 BoneIndex = PreviewMesh->GetBoneIndex(Bone);
                if (BoneIndex == INDEX_NONE || JJAnimReviewTargets::Violates(Transform, Size,
                    PreviewMesh->GetBoneTransform(BoneIndex).GetLocation(), Rule))
                {
                    bFailed = true;
                    break;
                }
            }
        }
        const FLinearColor Color = bFailed ? FLinearColor::Red
            : (Index == Selected ? FLinearColor::Yellow : FLinearColor(0.2f, 0.75f, 1.0f));
        const FVector Half = Size * 0.5;
        Lines->DrawBox(FBox(-Half, Half), Transform.ToMatrixNoScale(), Color, 0);
        if (Labels.IsValidIndex(Index))
        {
            auto* Label = Labels[Index].Get();
            const FVector Position = Transform.GetLocation() + FVector(0, 0, Half.GetMax() + 5);
            Label->SetWorldLocation(Position);
            Label->SetTextRenderColor(Color.ToFColor(true));
            if (const auto Pinned = Editor.Pin())
            {
                if (const auto* Client = Pinned->GetEditorModeManager().GetFocusedViewportClient())
                {
                    Label->SetWorldRotation((Client->GetViewLocation() - Position).Rotation());
                }
            }
        }
    }
    if (bHasPartners)
    {
        DrawPartners(LivePose, LiveScene, SceneBasis, bSceneValid);
    }
    UpdateWeaponTransforms();
}

FJJReviewBox* SJJAnimReviewTargetPanel::SelectedBox()
{
    return State.IsValid() && State->Targets.Boxes.IsValidIndex(Selected) ? &State->Targets.Boxes[Selected] : nullptr;
}

FJJReviewAnchor SJJAnimReviewTargetPanel::DisplayedAnchor()
{
    return PendingWeapon.IsSet() ? PendingWeapon.GetValue() : SelectedBox()->Anchor;
}

FString SJJAnimReviewTargetPanel::UniqueName(const FString& Base) const
{
    FString Name = Base.Left(32);
    int32 Suffix = 2;
    while (State->Targets.Boxes.ContainsByPredicate([&](const FJJReviewBox& Box)
    {
        return Box.Name.Equals(Name, ESearchCase::IgnoreCase);
    }) || State->Targets.Partners.ContainsByPredicate([&](const FJJReviewPartner& Partner)
    {
        return Partner.Name.Equals(Name, ESearchCase::IgnoreCase);
    }))
    {
        Name = Base.Left(32) + FString::Printf(TEXT("_%d"), Suffix++);
    }
    return Name;
}

// A53: preserve a component-relative initial placement in the attach_me scene basis.
void SJJAnimReviewTargetPanel::PlaceInFrontOfMe(FJJReviewVector& Location, FJJReviewVector& Rotation) const
{
    const auto* Preview = Mesh();
    if (!Preview || !State->Targets.Partners.ContainsByPredicate([](const FJJReviewPartner& Partner)
    {
        return Partner.Align == TEXT("attach_me");
    }))
    {
        return;
    }
    FJJReviewPoseData Pose;
    FJJReviewSceneFrame Frame;
    FTransform Basis;
    if (LiveFrame(Resolved, Pose, Frame, Basis))
    {
        FTransform Component = Preview->GetComponentTransform();
        Component.SetScale3D(FVector::OneVector);
        const FTransform World = JJAnimReviewTargets::Offset(Location, Rotation) * Component;
        const FTransform Local = World.GetRelativeTransform(Basis);
        const FRotator Angles = Local.Rotator();
        Location = JJAnimReviewTargets::Vector(Local.GetLocation());
        Rotation = JJAnimReviewTargets::Vector(FVector(Angles.Roll, Angles.Pitch, Angles.Yaw));
    }
}

void SJJAnimReviewTargetPanel::AddBox(bool bDuplicate)
{
    if (!bLoaded || (bDuplicate && !SelectedBox()))
    {
        return;
    }
    FJJReviewBox Box;
    if (bDuplicate)
    {
        Box = *SelectedBox();
        Box.Name = UniqueName(Box.Name);
    }
    else
    {
        Box.Name = UniqueName(TEXT("Box"));
        Box.SizeCm = JJAnimReviewTargets::Vector(FVector(50));
        const FVector Front = FRotator(0, GetForwardYaw ? GetForwardYaw() : 90.0, 0).Vector() * 80.0;
        Box.LocationCm = JJAnimReviewTargets::Vector(Front + FVector(0, 0, 25));
        PlaceInFrontOfMe(Box.LocationCm, Box.RotationDegrees);
    }
    PendingAnchorWorld.Reset();
    Edit([&](FJJReviewTargets& Next)
    {
        PendingWeapon.Reset();
        DetailsScroll.Reset();
        Selected = Next.Boxes.Add(Box);
        SelectedPartner = INDEX_NONE;
    });
}

void SJJAnimReviewTargetPanel::RemoveBox()
{
    if (!SelectedBox())
    {
        return;
    }
    PendingAnchorWorld.Reset();
    Edit([&](FJJReviewTargets& Next)
    {
        PendingWeapon.Reset();
        DetailsScroll.Reset();
        const FString Name = Next.Boxes[Selected].Name;
        Next.Boxes.RemoveAt(Selected);
        Next.Rules.RemoveAll([&](const FJJReviewBoxRule& Rule)
        {
            return Rule.Box == Name;
        });
        Selected = Next.Boxes.IsEmpty() ? INDEX_NONE : FMath::Min(Selected, Next.Boxes.Num() - 1);
    });
}

void SJJAnimReviewTargetPanel::ChangeAnchor(const FJJReviewAnchor& Anchor)
{
    if (!SelectedBox())
    {
        return;
    }

    if (Anchor.Kind == TEXT("weapon") && Anchor.WeaponMesh.IsEmpty())
    {
        PendingWeapon = Anchor;
        RebuildRows();
        Notify(TEXT("무기 메시를 고르면 적용됩니다."));
        return;
    }

    PendingWeapon.Reset();
    FTransform World;
    FVector Size;
    bool bHadWorld = GetWorldBox(Selected, World, Size);
    if (!bHadWorld && PendingAnchorWorld.IsSet())
    {
        World = PendingAnchorWorld.GetValue();
        bHadWorld = true;
    }
    FJJReviewTargets Draft = State->Targets;
    Draft.Boxes[Selected].Anchor = Anchor;
    UDebugSkelMeshComponent* Preview = Mesh();
    auto Candidate = JJAnimReviewEngineCompat::ResolveTargets(Animation(), Draft, Preview ? Preview->GetSkeletalMeshAsset() : nullptr, &PartnerCache);
    if (!Candidate.Boxes.IsValidIndex(Selected))
    {
        return;
    }
    const auto& ResolvedBox = Candidate.Boxes[Selected];
    FTransform NewAnchor = FTransform::Identity;
    bool bHasAnchor = ResolvedBox.Error.IsEmpty();
    if (!Candidate.Partners.IsEmpty())
    {
        bHasAnchor = ResolveAnchorWorld(Candidate, Selected, NewAnchor);
    }
    else if (Anchor.Kind == TEXT("floor"))
    {
        NewAnchor = FloorBasis();
    }
    else if (Preview)
    {
        const int32 Bone = Preview->GetBoneIndex(ResolvedBox.Bone);
        bHasAnchor &= Bone != INDEX_NONE;
        if (bHasAnchor)
        {
            NewAnchor = ResolvedBox.Local * Preview->GetBoneTransform(Bone);
        }
    }
    else
    {
        bHasAnchor = false;
    }
    if (bHadWorld && !bHasAnchor)
    {
        PendingAnchorWorld = World;
    }
    else if (bHasAnchor)
    {
        PendingAnchorWorld.Reset();
    }
    bool bUnchanged = false;
    const bool bEdited = Edit([&](FJJReviewTargets& Next)
    {
        auto& Box = Next.Boxes[Selected];
        Box.Anchor = Anchor;
        if (bHadWorld && bHasAnchor)
        {
            JJAnimReviewTargetPanelCompatPrivate::SetOffset(Box, World, NewAnchor);
        }
    }, &bUnchanged);
    if (!bEdited)
    {
        RebuildRows();
    }

    if (!bHasAnchor)
    {
        const FString Warning = ResolvedBox.Error.IsEmpty()
            ? TEXT("새 기준의 화면 위치를 계산할 수 없어 기존 배치 값을 유지합니다.")
            : ResolvedBox.Error;
        if (bEdited)
        {
            PlacementWarnings.Add(Warning);
        }
        else if (bUnchanged)
        {
            Notify(Warning);
        }
    }
}

void SJJAnimReviewTargetPanel::AddRule(const FString& Kind)
{
    if (!SelectedBox())
    {
        return;
    }
    TArray<FName> Bones = GetSelectedBones ? GetSelectedBones() : TArray<FName>();
    Bones.Remove(NAME_None);
    if (Bones.IsEmpty())
    {
        Notify(TEXT("조건에 사용할 본을 먼저 선택하세요."));
        return;
    }
    FJJReviewBoxRule Rule;
    Rule.Box = SelectedBox()->Name;
    Rule.Kind = Kind;
    Rule.Bones = MoveTemp(Bones);
    const FIntPoint Range = GetSelectedRange ? GetSelectedRange() : FIntPoint(-1, -1);
    Rule.StartFrame = Range.X;
    Rule.EndFrame = Range.Y;
    FJJReviewTargets Next = State->Targets;
    Next.Rules.Add(Rule);
    FString Error;
    if (!JJAnimReviewTargets::ValidateTargets(Next, Next.Asset, Error))
    {
        Notify(Error);
        return;
    }
    Edit([&](FJJReviewTargets& Value)
    {
        Value.Rules.Add(Rule);
    });
}

void SJJAnimReviewTargetPanel::EditRule(int32 Index, const TFunction<void(FJJReviewBoxRule&)>& Operation)
{
    if (!State.IsValid() || !State->Targets.Rules.IsValidIndex(Index))
    {
        return;
    }
    FJJReviewTargets Candidate = State->Targets;
    Operation(Candidate.Rules[Index]);
    FString Error;
    if (!JJAnimReviewTargets::ValidateTargets(Candidate, Candidate.Asset, Error))
    {
        Notify(Error);
        RebuildRows();
        return;
    }
    Edit([&](FJJReviewTargets& Next)
    {
        Next = MoveTemp(Candidate);
    });
}

TArray<FString> SJJAnimReviewTargetPanel::SocketNames(const FString& WeaponPath) const
{
    TArray<FString> Result;
    USkeletalMesh* Skeletal = nullptr;
    USkeleton* Skeleton = nullptr;
    if (WeaponPath.IsEmpty())
    {
        if (const auto* Preview = Mesh())
        {
            Skeletal = Preview->GetSkeletalMeshAsset();
        }
        Skeleton = Animation() ? Animation()->GetSkeleton() : nullptr;
    }
    else
    {
        Result.Add(TEXT(""));
        UObject* Object = FSoftObjectPath(WeaponPath).TryLoad();
        if (const auto* Static = Cast<UStaticMesh>(Object))
        {
            for (const auto& Socket : Static->Sockets)
            {
                if (Socket)
                {
                    Result.AddUnique(Socket->SocketName.ToString());
                }
            }
        }
        Skeletal = Cast<USkeletalMesh>(Object);
        Skeleton = Skeletal ? Skeletal->GetSkeleton() : nullptr;
    }
    if (Skeletal)
    {
        for (const auto* Socket : Skeletal->GetActiveSocketList())
        {
            if (Socket)
            {
                Result.AddUnique(Socket->SocketName.ToString());
            }
        }
    }
    if (Skeleton)
    {
        for (const auto& Socket : Skeleton->Sockets)
        {
            if (Socket)
            {
                Result.AddUnique(Socket->SocketName.ToString());
            }
        }
        const auto& Ref = Skeletal ? Skeletal->GetRefSkeleton() : Skeleton->GetReferenceSkeleton();
        for (int32 Index = 0; Index < Ref.GetNum(); ++Index)
        {
            Result.AddUnique(Ref.GetBoneName(Index).ToString());
        }
    }
    Result.Sort();
    return Result;
}

void SJJAnimReviewTargetPanel::RebuildRows()
{
    using namespace JJAnimReviewTargetPanelCompatPrivate;
    if (!Rows.IsValid())
    {
        return;
    }

    const float ScrollOffset = DetailsScroll.IsValid() ? DetailsScroll->GetScrollOffset() : 0.0f;
    DetailsScroll.Reset();
    Rows->ClearChildren();
    Rows->AddSlot().AutoHeight()
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("추가"), [this]()
            {
                AddBox(false);
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("복제"), [this]()
            {
                AddBox(true);
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("삭제"), [this]()
            {
                RemoveBox();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SCheckBox)
            .IsChecked_Lambda([this]()
            {
                return ModeActive() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
            })
            .OnCheckStateChanged_Lambda([this](ECheckBoxState)
            {
                ToggleMode();
            })
            [
                SNew(STextBlock).Text(Text(TEXT("배치")))
            ]
        ]
    ];
    if (!bLoaded || !State.IsValid())
    {
        Rows->AddSlot().AutoHeight()
        [
            SNew(STextBlock).Text(Text(TEXT("대상 파일을 읽을 수 없습니다. 새로고침하세요.")))
        ];
        return;
    }
    TArray<FString> Names;
    for (const auto& Box : State->Targets.Boxes)
    {
        Names.Add(Box.Name);
    }
    if (!Names.IsEmpty())
    {
        Rows->AddSlot().AutoHeight()
        [
            Choice(Names.IsValidIndex(Selected) ? Names[Selected] : TEXT("육면체 선택"), Names, [this](const FString& Name)
            {
                const int32 Index = State->Targets.Boxes.IndexOfByPredicate([&](const FJJReviewBox& Box)
                {
                    return Box.Name == Name;
                });
                Select(Index);
            })
        ];
    }
    BuildPartnerRows();
    const FJJReviewBox* Box = SelectedBox();
    if (!Box)
    {
        if (DetailsScroll.IsValid())
        {
            DetailsScroll->SetScrollOffset(ScrollOffset);
        }
        return;
    }
    auto Details = SNew(SVerticalBox);
    Rows->AddSlot().AutoHeight()
    [
        SNew(SBox).MaxDesiredHeight(340)
        [
            SAssignNew(DetailsScroll, SScrollBox)
            + SScrollBox::Slot()
            [
                Details
            ]
        ]
    ];
    Details->AddSlot().AutoHeight()
    [
        SNew(SEditableTextBox).Text(Text(Box->Name)).OnTextCommitted_Lambda([this](const FText& Name, ETextCommit::Type)
        {
            if (!SelectedBox())
            {
                return;
            }
            const FString NewName = Name.ToString();
            FJJReviewTargets Candidate = State->Targets;
            const FString OldName = Candidate.Boxes[Selected].Name;
            Candidate.Boxes[Selected].Name = NewName;
            for (auto& Rule : Candidate.Rules)
            {
                if (Rule.Box == OldName)
                {
                    Rule.Box = NewName;
                }
            }
            FString Error;
            if (!JJAnimReviewTargets::ValidateTargets(Candidate, Candidate.Asset, Error))
            {
                Notify(Error);
                RebuildRows();
                return;
            }
            Edit([&](FJJReviewTargets& Next)
            {
                Next = MoveTemp(Candidate);
            });
        })
    ];
    const TCHAR* LabelsText[] = {TEXT("크기 cm"), TEXT("위치 cm"), TEXT("회전 roll/pitch/yaw")};
    FJJReviewVector FJJReviewBox::* Members[] = {&FJJReviewBox::SizeCm, &FJJReviewBox::LocationCm, &FJJReviewBox::RotationDegrees};
    for (int32 Field = 0; Field < 3; ++Field)
    {
        auto Row = SNew(SHorizontalBox);
        Row->AddSlot().AutoWidth()
        [
            SNew(STextBlock).Text(Text(LabelsText[Field]))
        ];
        const auto Member = Members[Field];
        const FJJReviewVector& Value = Box->*Member;
        double FJJReviewVector::* Axes[] = {&FJJReviewVector::X, &FJJReviewVector::Y, &FJJReviewVector::Z};
        for (auto Axis : Axes)
        {
            Row->AddSlot().FillWidth(1)
            [
                Number(Value.*Axis, Field == 0 ? 1.0 : -1.e12, Field == 0 ? 10000.0 : 1.e12,
                    [this, Member, Axis](double NewValue)
                    {
                        Edit([&](FJJReviewTargets& Next)
                        {
                            (Next.Boxes[Selected].*Member).*Axis = NewValue;
                        });
                    })
            ];
        }
        Details->AddSlot().AutoHeight()
        [
            Row
        ];
    }
    const FJJReviewAnchor DisplayAnchor = DisplayedAnchor();
    FString KindLabel = TEXT("무기 소켓");
    if (DisplayAnchor.Kind == TEXT("floor"))
    {
        KindLabel = TEXT("바닥");
    }
    else if (DisplayAnchor.Kind == TEXT("bone"))
    {
        KindLabel = TEXT("본/소켓");
    }

    TArray<FString> AnchorKinds = {TEXT("바닥"), TEXT("본/소켓"), TEXT("무기 소켓")};
    if (!State->Targets.Partners.IsEmpty())
    {
        AnchorKinds.Add(TEXT("상대 본/소켓"));
    }
    if (DisplayAnchor.Kind == TEXT("partner"))
    {
        KindLabel = TEXT("상대 본/소켓");
    }
    Details->AddSlot().AutoHeight()
    [
        Choice(KindLabel, AnchorKinds, [this](const FString& Kind)
        {
            FJJReviewAnchor Anchor = DisplayedAnchor();
            if (Kind == TEXT("바닥"))
            {
                Anchor = FJJReviewAnchor();
            }
            else if (Kind == TEXT("상대 본/소켓"))
            {
                Anchor = FJJReviewAnchor();
                Anchor.Kind = TEXT("partner");
                for (const auto& Partner : Resolved.Partners)
                {
                    const auto Sockets = PartnerSockets(Partner);
                    if (!Sockets.IsEmpty() && (Anchor.Socket.IsNone() || Partner.Error.IsEmpty()))
                    {
                        Anchor.Partner = Partner.Partner.Name;
                        Anchor.Socket = FName(*Sockets[0]);
                        if (Partner.Error.IsEmpty())
                        {
                            break;
                        }
                    }
                }
                if (Anchor.Socket.IsNone())
                {
                    Notify(TEXT("상대의 소켓 또는 본을 찾을 수 없습니다."));
                    return;
                }
            }
            else
            {
                if (Anchor.Kind == TEXT("partner"))
                {
                    Anchor = FJJReviewAnchor();
                }
                Anchor.Kind = Kind == TEXT("본/소켓") ? TEXT("bone") : TEXT("weapon");
                if (Anchor.Kind == TEXT("bone"))
                {
                    Anchor.WeaponMesh.Reset();
                    Anchor.WeaponSocket = NAME_None;
                }
                if (Anchor.Socket.IsNone())
                {
                    const auto Bones = GetSelectedBones ? GetSelectedBones() : TArray<FName>();
                    const auto Sockets = SocketNames(FString());
                    if (!Bones.IsEmpty())
                    {
                        Anchor.Socket = Bones[0];
                    }
                    else if (!Sockets.IsEmpty())
                    {
                        Anchor.Socket = FName(*Sockets[0]);
                    }
                }
            }
            ChangeAnchor(Anchor);
        })
    ];
    if (DisplayAnchor.Kind == TEXT("partner"))
    {
        BuildPartnerAnchorRows(Details, DisplayAnchor);
    }
    else if (DisplayAnchor.Kind != TEXT("floor"))
    {
        Details->AddSlot().AutoHeight()
        [
            Choice(DisplayAnchor.Socket.ToString(), SocketNames(FString()), [this](const FString& Name)
            {
                auto Anchor = DisplayedAnchor();
                Anchor.Socket = FName(*Name);
                ChangeAnchor(Anchor);
            })
        ];
    }
    if (DisplayAnchor.Kind == TEXT("weapon"))
    {
        Details->AddSlot().AutoHeight()
        [
            SNew(SObjectPropertyEntryBox)
            .AllowedClass(UObject::StaticClass())
            .ObjectPath(DisplayAnchor.WeaponMesh)
            .OnShouldFilterAsset_Lambda([](const FAssetData& Asset)
            {
                return Asset.AssetClassPath != UStaticMesh::StaticClass()->GetClassPathName()
                    && Asset.AssetClassPath != USkeletalMesh::StaticClass()->GetClassPathName();
            })
            .OnObjectChanged_Lambda([this](const FAssetData& Asset)
            {
                auto Anchor = DisplayedAnchor();
                Anchor.WeaponMesh = Asset.IsValid() ? Asset.GetSoftObjectPath().ToString() : FString();
                Anchor.WeaponSocket = NAME_None;
                ChangeAnchor(Anchor);
            })
        ];
        if (!DisplayAnchor.WeaponMesh.IsEmpty())
        {
            Details->AddSlot().AutoHeight()
            [
                Choice(DisplayAnchor.WeaponSocket.IsNone() ? TEXT("무기 원점") : DisplayAnchor.WeaponSocket.ToString(),
                    SocketNames(DisplayAnchor.WeaponMesh), [this](const FString& Name)
                    {
                        auto Anchor = DisplayedAnchor();
                        Anchor.WeaponSocket = FName(*Name);
                        ChangeAnchor(Anchor);
                    })
            ];
        }
    }
    if (Resolved.Boxes.IsValidIndex(Selected) && !Resolved.Boxes[Selected].Error.IsEmpty())
    {
        Details->AddSlot().AutoHeight()
        [
            SNew(STextBlock).Text(Text(Resolved.Boxes[Selected].Error)).AutoWrapText(true)
        ];
    }
    Details->AddSlot().AutoHeight()
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("닿아야 함 추가"), [this]()
            {
                AddRule(TEXT("contact"));
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            Button(TEXT("들어가면 안 됨 추가"), [this]()
            {
                AddRule(TEXT("avoid"));
            })
        ]
    ];
    for (int32 Index = 0; Index < State->Targets.Rules.Num(); ++Index)
    {
        const auto& Rule = State->Targets.Rules[Index];
        if (Rule.Box != Box->Name)
        {
            continue;
        }
        TArray<FString> Bones;
        for (FName Bone : Rule.Bones)
        {
            Bones.Add(Bone.ToString());
        }
        Details->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                Choice(Rule.Kind == TEXT("contact") ? TEXT("닿아야 함") : TEXT("들어가면 안 됨"),
                    {TEXT("닿아야 함"), TEXT("들어가면 안 됨")}, [this, Index](const FString& Kind)
                    {
                        EditRule(Index, [&](FJJReviewBoxRule& Item)
                        {
                            Item.Kind = Kind == TEXT("닿아야 함") ? TEXT("contact") : TEXT("avoid");
                            Item.Face = TEXT("any");
                        });
                    })
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                SNew(STextBlock).Text(Text(FString::Join(Bones, TEXT(", ")))).AutoWrapText(true)
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                Button(TEXT("선택 본으로 변경"), [this, Index]()
                {
                    const auto Selection = GetSelectedBones ? GetSelectedBones() : TArray<FName>();
                    if (Selection.IsEmpty())
                    {
                        Notify(TEXT("본을 선택하세요."));
                        return;
                    }
                    EditRule(Index, [&](FJJReviewBoxRule& Item)
                    {
                        Item.Bones = Selection;
                    });
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                Button(TEXT("삭제"), [this, Index]()
                {
                    Edit([&](FJJReviewTargets& Next)
                    {
                        Next.Rules.RemoveAt(Index);
                    });
                })
            ]
        ];
        if (Rule.Kind == TEXT("contact"))
        {
            Details->AddSlot().AutoHeight()
            [
                Choice(Rule.Face, {TEXT("any"), TEXT("+X"), TEXT("-X"), TEXT("+Y"), TEXT("-Y"), TEXT("+Z"), TEXT("-Z")},
                    [this, Index](const FString& Face)
                    {
                        EditRule(Index, [&](FJJReviewBoxRule& Item)
                        {
                            Item.Face = Face;
                        });
                    })
            ];
        }
        Details->AddSlot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(STextBlock).Text(Text(TEXT("구간 (-1=전체)")))
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Number(Rule.StartFrame, -1, MAX_int32, [this, Index](double Value)
                {
                    EditRule(Index, [&](FJJReviewBoxRule& Item)
                    {
                        Item.StartFrame = FMath::RoundToInt(Value);
                        Item.EndFrame = Item.StartFrame == -1 ? -1 : FMath::Max(Item.EndFrame, Item.StartFrame);
                    });
                })
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Number(Rule.EndFrame, -1, MAX_int32, [this, Index](double Value)
                {
                    EditRule(Index, [&](FJJReviewBoxRule& Item)
                    {
                        Item.EndFrame = FMath::RoundToInt(Value);
                        Item.StartFrame = Item.EndFrame == -1 ? -1 : FMath::Clamp(Item.StartFrame, 0, Item.EndFrame);
                    });
                })
            ]
        ];
        Details->AddSlot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(STextBlock).Text(Text(TEXT("반지름 cm")))
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Number(Rule.RadiusCm, 0, 100, [this, Index](double NewValue)
                {
                    EditRule(Index, [&](FJJReviewBoxRule& Item)
                    {
                        Item.RadiusCm = NewValue;
                    });
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(STextBlock).Text(Text(TEXT("허용 cm")))
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                Number(Rule.ToleranceCm, 0, 100, [this, Index](double NewValue)
                {
                    EditRule(Index, [&](FJJReviewBoxRule& Item)
                    {
                        Item.ToleranceCm = NewValue;
                    });
                })
            ]
        ];
    }

    DetailsScroll->SetScrollOffset(ScrollOffset);
}


