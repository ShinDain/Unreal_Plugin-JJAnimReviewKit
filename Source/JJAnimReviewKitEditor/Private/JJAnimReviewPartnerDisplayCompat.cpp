#include "JJAnimReviewTargetPanel.h"
#include "JJAnimReviewEngineCompat.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/LineBatchComponent.h"
#include "IPersonaPreviewScene.h"
#include "IAnimationEditor.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"

namespace JJAnimReviewPartnerDisplayCompatPrivate
{
    void SetOffset(FJJReviewVector& Location, FJJReviewVector& Rotation, const FTransform& Local)
    {
        const FRotator Rotator = Local.Rotator();
        Location = JJAnimReviewTargets::Vector(Local.GetLocation());
        Rotation = JJAnimReviewTargets::Vector(FVector(Rotator.Roll, Rotator.Pitch, Rotator.Yaw));
    }
}

bool SJJAnimReviewTargetPanel::LiveFrame(const FJJReviewResolvedTargets& Targets, FJJReviewPoseData& Pose,
    FJJReviewSceneFrame& Frame, FTransform& Basis) const
{
    auto* Preview = Mesh();
    if (!Preview || !Preview->GetSkeletalMeshAsset())
    {
        return false;
    }
    const bool bAttachMe = Targets.Partners.ContainsByPredicate([](const FJJReviewResolvedPartner& Partner)
    {
        return Partner.Partner.Align == TEXT("attach_me");
    });
    Basis = bAttachMe ? Preview->GetComponentTransform() : FloorBasis();
    const auto& Ref = Preview->GetSkeletalMeshAsset()->GetRefSkeleton();
    FJJReviewPoseSample Sample;
    Sample.SourceFrame = CurrentFrame();
    if (Preview->GetSingleNodeInstance())
    {
        Sample.TimeSeconds = Preview->GetSingleNodeInstance()->GetCurrentTime();
    }
    for (int32 Index = 0; Index < Ref.GetNum(); ++Index)
    {
        Pose.BoneNames.Add(Ref.GetBoneName(Index));
        Pose.ParentIndices.Add(Ref.GetParentIndex(Index));
        Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Preview->GetBoneTransform(Index).GetRelativeTransform(Basis)));
    }
    // Persona supplies the live pose, including user edits and preview root processing.
    Frame = JJAnimReviewTargets::SceneFrame(Targets, Pose, Sample, false);
    if (bAttachMe)
    {
        Basis = Frame.MyComponent.Inverse() * Preview->GetComponentTransform();
    }
    return Frame.bValid;
}

bool SJJAnimReviewTargetPanel::ResolveAnchorWorld(const FJJReviewResolvedTargets& Targets, int32 Index, FTransform& Transform) const
{
    if (!Targets.Boxes.IsValidIndex(Index))
    {
        return false;
    }
    FJJReviewPoseData Pose;
    FJJReviewSceneFrame Frame;
    FTransform Basis;
    if (!LiveFrame(Targets, Pose, Frame, Basis)
        || !JJAnimReviewTargets::SceneAnchor(Targets, Targets.Boxes[Index], Pose, Frame, Transform))
    {
        return false;
    }
    Transform = Transform * Basis;
    return true;
}

int32 SJJAnimReviewTargetPanel::PartnerCount() const
{
    return State.IsValid() && bLoaded ? State->Targets.Partners.Num() : 0;
}

bool SJJAnimReviewTargetPanel::HasPartnerSelection() const
{
    return State.IsValid() && State->Targets.Partners.IsValidIndex(SelectedPartner);
}

void SJJAnimReviewTargetPanel::SelectPartner(int32 Index)
{
    if (!State.IsValid() || !State->Targets.Partners.IsValidIndex(Index))
    {
        return;
    }
    SelectedPartner = Index;
    Selected = INDEX_NONE;
    PendingWeapon.Reset();
    PendingAnchorWorld.Reset();
    DetailsScroll.Reset();
    RebuildRows();
    Draw();
    if (const auto Preview = Scene())
    {
        Preview->InvalidateViews();
    }
}

bool SJJAnimReviewTargetPanel::GetWorldPartner(int32 Index, FTransform& Transform) const
{
    FJJReviewPoseData Pose;
    FJJReviewSceneFrame Frame;
    FTransform Basis;
    if (!LiveFrame(Resolved, Pose, Frame, Basis) || !Frame.Partners.IsValidIndex(Index) || !Frame.Partners[Index].bValid)
    {
        return false;
    }
    Transform = Frame.Partners[Index].Component * Basis;
    return true;
}

bool SJJAnimReviewTargetPanel::GetSelectedTransform(FTransform& Transform) const
{
    if (HasPartnerSelection())
    {
        return GetWorldPartner(SelectedPartner, Transform);
    }
    FVector Size;
    return GetWorldBox(Selected, Transform, Size);
}

void SJJAnimReviewTargetPanel::ResetPartnerDisplays()
{
    const auto Preview = BoundScene.Pin();
    for (auto& Display : PartnerDisplays)
    {
        if (Display.Component.IsValid())
        {
            if (Preview && Display.Component->IsRegistered())
            {
                Preview->RemoveComponent(Display.Component.Get());
            }
            Display.Component->DestroyComponent();
        }
        if (Display.Label.IsValid())
        {
            if (Preview)
            {
                Preview->RemoveComponent(Display.Label.Get());
            }
            Display.Label->DestroyComponent();
        }
    }
    PartnerDisplays.Reset();
}

void SJJAnimReviewTargetPanel::ResolvePartnerDisplays()
{
    const auto Preview = Scene();
    if (!Preview || !Preview->GetActor())
    {
        return;
    }
    PartnerDisplays.SetNum(Resolved.Partners.Num());
    for (int32 Index = 0; Index < Resolved.Partners.Num(); ++Index)
    {
        const auto& Partner = Resolved.Partners[Index];
        auto& Display = PartnerDisplays[Index];
        if (!Partner.Error.IsEmpty() || !Partner.Data)
        {
            continue;
        }
        Display.Component.Reset(JJAnimReviewEngineCompat::CreatePartnerMesh(Partner.Data->MeshPath, Preview->GetActor()));
        if (!Display.Component.IsValid()
            || !JJAnimReviewEngineCompat::PoseMapping(Cast<USkeletalMesh>(Display.Component->GetSkinnedAsset()), Partner.Data->Pose.BoneNames,
                Display.Mapping, Display.Parents))
        {
            continue;
        }
        Display.Component->SetVisibility(false);
        Preview->AddComponent(Display.Component.Get(), FTransform::Identity);
        Display.Label.Reset(NewObject<UTextRenderComponent>(Preview->GetActor(), NAME_None, RF_Transient));
        Display.Label->SetText(FText::FromString(Partner.Partner.Name));
        Display.Label->SetHorizontalAlignment(EHTA_Center);
        Display.Label->SetWorldSize(8.0f);
        Display.Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Display.Label->SetCastShadow(false);
        Display.Label->bSelectable = false;
        Display.Label->SetComponentTickEnabled(false);
        Preview->AddComponent(Display.Label.Get(), FTransform::Identity);
    }
}

void SJJAnimReviewTargetPanel::DrawPartners(const FJJReviewPoseData& Pose, const FJJReviewSceneFrame& Frame,
    const FTransform& Basis, bool bValid)
{
    for (int32 Index = 0; Index < PartnerDisplays.Num(); ++Index)
    {
        auto& Display = PartnerDisplays[Index];
        if (!Display.Component.IsValid() || !Display.Label.IsValid())
        {
            continue;
        }
        const bool bShow = bValid && Frame.Partners.IsValidIndex(Index) && Frame.Partners[Index].bValid;
        Display.Component->SetVisibility(bShow);
        Display.Label->SetVisibility(bShow);
        if (!bShow)
        {
            continue;
        }
        const auto& Part = Frame.Partners[Index];
        const FTransform World = Part.Component * Basis;
        Display.Component->SetWorldTransform(World);
        Display.ComponentPose.Reset();
        for (int32 Bone : Display.Mapping)
        {
            Display.ComponentPose.Add(Part.Bones[Bone]);
        }
        JJAnimReviewEngineCompat::ApplyLocalPose(Display.Component.Get(), Display.Parents, Display.ComponentPose);
        const FLinearColor Color = Index == SelectedPartner ? FLinearColor::Yellow : FLinearColor(0.2f, 0.75f, 1.0f);
        const FVector Origin = World.GetLocation();
        Display.Label->SetWorldLocation(Origin + FVector(0, 0, 12));
        Display.Label->SetTextRenderColor(Color.ToFColor(true));
        if (const auto Pinned = Editor.Pin())
        {
            if (const auto* Client = Pinned->GetEditorModeManager().GetFocusedViewportClient())
            {
                Display.Label->SetWorldRotation((Client->GetViewLocation() - Display.Label->GetComponentLocation()).Rotation());
            }
        }
    }
    if (!bValid)
    {
        return;
    }
    for (const auto& Rule : State->Targets.DistanceRules)
    {
        FVector A;
        FVector B;
        if (JJAnimReviewTargets::Applies(Rule, CurrentFrame())
            && JJAnimReviewTargets::DistancePoints(Resolved, Rule, Pose, Frame, A, B))
        {
            const FLinearColor Color = FVector::Distance(A, B) > Rule.MaxCm ? FLinearColor::Red : FLinearColor(0.2f, 0.75f, 1.0f);
            Lines->DrawLine(Basis.TransformPosition(A), Basis.TransformPosition(B), Color, 0);
        }
    }
}

bool SJJAnimReviewTargetPanel::SolvePartnerWorld(FJJReviewTargets& Draft, int32 Index, const FTransform& World)
{
    using namespace JJAnimReviewPartnerDisplayCompatPrivate;
    auto* Preview = Mesh();
    if (!Preview || !Draft.Partners.IsValidIndex(Index))
    {
        return false;
    }
    FJJReviewResolvedTargets Candidate;
    if (bDragging)
    {
        Candidate = Resolved;
        Candidate.Partners[Index].Partner = Draft.Partners[Index];
    }
    else
    {
        Candidate = JJAnimReviewEngineCompat::ResolveTargets(Animation(), Draft, Preview->GetSkeletalMeshAsset(), &PartnerCache);
    }
    FJJReviewPoseData Pose;
    FJJReviewSceneFrame Frame;
    FTransform Basis;
    if (!LiveFrame(Candidate, Pose, Frame, Basis) || !Frame.Partners.IsValidIndex(Index) || !Frame.Partners[Index].bValid)
    {
        return false;
    }
    auto& Partner = Draft.Partners[Index];
    const auto& Part = Candidate.Partners[Index];
    if (Partner.Align == TEXT("offset"))
    {
        SetOffset(Partner.LocationCm, Partner.RotationDegrees, World.GetRelativeTransform(Basis));
    }
    else if (Partner.Align == TEXT("attach_to_me"))
    {
        const int32 Bone = Pose.BoneNames.IndexOfByKey(Part.Bone);
        if (!Frame.MyPose.ComponentTransforms.IsValidIndex(Bone))
        {
            return false;
        }
        const FTransform Socket = Part.SocketLocal * Frame.MyPose.ComponentTransforms[Bone].ToTransform() * Frame.MyComponent;
        JJAnimReviewTargets::SolveAttachment(Partner, World.GetRelativeTransform(Basis), Socket, Frame.MyComponent);
    }
    else
    {
        const int32 Bone = Part.Data->Pose.BoneNames.IndexOfByKey(Part.Bone);
        if (!Frame.Partners[Index].Bones.IsValidIndex(Bone))
        {
            return false;
        }
        const FTransform Socket = Part.SocketLocal * Frame.Partners[Index].Bones[Bone];
        JJAnimReviewTargets::SolveAttachment(Partner, Preview->GetComponentTransform().GetRelativeTransform(World),
            Socket, FTransform::Identity);
    }
    return true;
}

void SJJAnimReviewTargetPanel::PreserveScenePlacement(FJJReviewTargets& Draft, const FString& EditedPartner)
{
    using namespace JJAnimReviewPartnerDisplayCompatPrivate;
    auto* Preview = Mesh();
    if (!Preview)
    {
        PlacementWarnings.Add(TEXT("장면 위치를 계산할 수 없어 기존 배치 값을 유지합니다."));
        return;
    }
    const auto Candidate = JJAnimReviewEngineCompat::ResolveTargets(Animation(), Draft, Preview->GetSkeletalMeshAsset(), &PartnerCache);
    FJJReviewPoseData OldPose;
    FJJReviewSceneFrame OldFrame;
    FTransform OldBasis;
    FJJReviewPoseData NewPose;
    FJJReviewSceneFrame NewFrame;
    FTransform NewBasis;
    if (!LiveFrame(Resolved, OldPose, OldFrame, OldBasis) || !LiveFrame(Candidate, NewPose, NewFrame, NewBasis))
    {
        PlacementWarnings.Add(TEXT("장면 위치를 계산할 수 없어 기존 배치 값을 유지합니다."));
        return;
    }
    for (int32 Index = 0; Index < Draft.Boxes.Num(); ++Index)
    {
        auto& Box = Draft.Boxes[Index];
        if (Box.Anchor.Kind == TEXT("floor")
            && (!OldBasis.Equals(NewBasis) || State->Targets.Boxes[Index].Anchor.Kind != TEXT("floor")))
        {
            FTransform World;
            FVector Size;
            if (GetWorldBox(Index, World, Size))
            {
                SetOffset(Box.LocationCm, Box.RotationDegrees, World.GetRelativeTransform(NewBasis));
            }
            else
            {
                PlacementWarnings.Add(TEXT("육면체의 화면 위치를 계산할 수 없습니다."));
            }
        }
    }
    if (OldBasis.Equals(NewBasis))
    {
        return;
    }
    for (auto& Partner : Draft.Partners)
    {
        if (Partner.Align != TEXT("offset") || Partner.Name == EditedPartner)
        {
            continue;
        }
        const int32 Index = JJAnimReviewTargets::PartnerIndex(Resolved, Partner.Name);
        FTransform World;
        if (GetWorldPartner(Index, World))
        {
            SetOffset(Partner.LocationCm, Partner.RotationDegrees, World.GetRelativeTransform(NewBasis));
        }
        else
        {
            PlacementWarnings.Add(TEXT("상대의 화면 위치를 계산할 수 없습니다: ") + Partner.Name);
        }
    }
}
