#include "JJAnimReviewTargets.h"
#include "JJAnimReviewComparison.h"
#include "JJAnimReviewNotes.h"

namespace JJAnimReviewPartnerScenePrivate
{
    void SetOffset(FJJReviewPartner& Partner, const FTransform& Local)
    {
        const FRotator Rotation = Local.Rotator();
        Partner.LocationCm = JJAnimReviewTargets::Vector(Local.GetLocation());
        Partner.RotationDegrees = JJAnimReviewTargets::Vector(FVector(Rotation.Roll, Rotation.Pitch, Rotation.Yaw));
    }

    bool PartnerSocket(const FJJReviewResolvedPartner& Partner, const FJJReviewPartnerFrame& Frame, FTransform& Socket)
    {
        if (!Partner.Data || !Frame.bValid)
        {
            return false;
        }
        const int32 Index = Partner.Data->Pose.BoneNames.IndexOfByKey(Partner.Bone);
        if (!Frame.Bones.IsValidIndex(Index))
        {
            return false;
        }
        Socket = Partner.SocketLocal * Frame.Bones[Index] * Frame.Component;
        return true;
    }
}

FTransform JJAnimReviewTargets::Offset(const FJJReviewVector& Location, const FJJReviewVector& Rotation)
{
    return FTransform(FRotator(Rotation.Y, Rotation.Z, Rotation.X), Vector(Location));
}

FTransform JJAnimReviewTargets::Attach(const FJJReviewPartner& Partner, const FTransform& Socket, const FTransform& Basis)
{
    FTransform Body = Offset(Partner.LocationCm, Partner.RotationDegrees) * Socket;
    if (Partner.bPositionOnly)
    {
        Body.SetRotation((Basis.GetRotation() * Offset({}, Partner.RotationDegrees).GetRotation()).GetNormalized());
    }
    Body.SetScale3D(FVector::OneVector);
    return Offset(Partner.MeshLocationCm, Partner.MeshRotationDegrees) * Body;
}

void JJAnimReviewTargets::SolveAttachment(FJJReviewPartner& Partner, const FTransform& Component,
    const FTransform& Socket, const FTransform& Basis)
{
    FTransform Body = Offset(Partner.MeshLocationCm, Partner.MeshRotationDegrees).Inverse() * Component;
    Body.SetScale3D(FVector::OneVector);
    FTransform Local = Body.GetRelativeTransform(Socket);
    if (Partner.bPositionOnly)
    {
        Local.SetRotation((Basis.GetRotation().Inverse() * Body.GetRotation()).GetNormalized());
    }
    JJAnimReviewPartnerScenePrivate::SetOffset(Partner, Local);
}

bool JJAnimReviewTargets::RootLock(const FJJReviewRootPolicy& Policy, const FJJReviewPoseData& Pose, double Time,
    FTransform& RawRoot, FTransform& LockedRoot)
{
    const int32 Root = Pose.ParentIndices.IndexOfByKey(INDEX_NONE);
    if (Policy.Mode == EJJReviewRootLock::None || Root == INDEX_NONE || Pose.Samples.IsEmpty())
    {
        return false;
    }
    RawRoot = JJAnimReviewComparison::AtTime(Pose, Root, Time);
    switch (Policy.Mode)
    {
    case EJJReviewRootLock::FirstFrame:
        LockedRoot = JJAnimReviewComparison::AtTime(Pose, Root, 0);
        break;
    case EJJReviewRootLock::RefPose:
        LockedRoot = Policy.RefRoot;
        break;
    default:
        LockedRoot = FTransform::Identity;
        break;
    }
    return true;
}

int32 JJAnimReviewTargets::PartnerIndex(const FJJReviewResolvedTargets& Targets, const FString& Name)
{
    return Targets.Partners.IndexOfByPredicate([&](const FJJReviewResolvedPartner& Partner)
    {
        return Partner.Partner.Name == Name;
    });
}

FJJReviewSceneFrame JJAnimReviewTargets::SceneFrame(const FJJReviewResolvedTargets& Targets,
    const FJJReviewPoseData& Pose, const FJJReviewPoseSample& Sample, bool bLockMyRoot)
{
    FJJReviewSceneFrame Frame;
    Frame.MyPose = Sample;
    Frame.Partners.SetNum(Targets.Partners.Num());
    for (int32 I = 0; I < Targets.Partners.Num(); ++I)
    {
        const auto& Partner = Targets.Partners[I];
        auto& Part = Frame.Partners[I];
        Part.bValid = Partner.Error.IsEmpty() && Partner.Data && !Partner.Data->Pose.Samples.IsEmpty();
        if (Part.bValid)
        {
            const auto& Data = *Partner.Data;
            const double Time = FMath::Clamp(Sample.TimeSeconds - Partner.Partner.StartOffsetSeconds, 0.0, Data.Pose.DurationSeconds);
            FTransform RawRoot;
            FTransform LockedRoot;
            const bool bLock = Partner.Partner.Align == TEXT("attach_to_me")
                && RootLock(Data.RootPolicy, Data.Pose, Time, RawRoot, LockedRoot);
            for (int32 Bone = 0; Bone < Data.Pose.BoneNames.Num(); ++Bone)
            {
                FTransform Transform = JJAnimReviewComparison::AtTime(Data.Pose, Bone, Time);
                if (bLock)
                {
                    Transform = JJAnimReviewNotes::RebaseRoot(Transform, RawRoot, LockedRoot);
                }
                Part.Bones.Add(Transform);
            }
        }
        if (Partner.Partner.Align == TEXT("offset"))
        {
            Part.Component = Offset(Partner.Partner.LocationCm, Partner.Partner.RotationDegrees);
        }
        else if (Partner.Partner.Align == TEXT("attach_me"))
        {
            FTransform Socket;
            if (!JJAnimReviewPartnerScenePrivate::PartnerSocket(Partner, Part, Socket))
            {
                Frame.bValid = false;
                continue;
            }
            Frame.MyComponent = Attach(Partner.Partner, Socket, Part.Component);
            FTransform RawRoot;
            FTransform LockedRoot;
            if (bLockMyRoot && RootLock(Targets.MyRootPolicy, Pose, Sample.TimeSeconds, RawRoot, LockedRoot))
            {
                const int32 Root = Pose.ParentIndices.IndexOfByKey(INDEX_NONE);
                if (Sample.ComponentTransforms.IsValidIndex(Root))
                {
                    RawRoot = Sample.ComponentTransforms[Root].ToTransform();
                }
                for (auto& Bone : Frame.MyPose.ComponentTransforms)
                {
                    Bone = FJJReviewTransform::FromTransform(JJAnimReviewNotes::RebaseRoot(Bone.ToTransform(), RawRoot, LockedRoot));
                }
            }
        }
    }
    for (int32 I = 0; I < Targets.Partners.Num(); ++I)
    {
        const auto& Partner = Targets.Partners[I];
        auto& Part = Frame.Partners[I];
        if (Partner.Partner.Align == TEXT("attach_to_me"))
        {
            const int32 Bone = Pose.BoneNames.IndexOfByKey(Partner.Bone);
            Part.bValid &= Frame.bValid && Frame.MyPose.ComponentTransforms.IsValidIndex(Bone);
            if (Part.bValid)
            {
                const FTransform Socket = Partner.SocketLocal * Frame.MyPose.ComponentTransforms[Bone].ToTransform() * Frame.MyComponent;
                Part.Component = Attach(Partner.Partner, Socket, Frame.MyComponent);
            }
        }
    }
    return Frame;
}

bool JJAnimReviewTargets::SceneAnchor(const FJJReviewResolvedTargets& Targets, const FJJReviewResolvedBox& Box,
    const FJJReviewPoseData& Pose, const FJJReviewSceneFrame& Frame, FTransform& Transform)
{
    if (!Frame.bValid || !Box.Error.IsEmpty())
    {
        return false;
    }
    if (Box.Box.Anchor.Kind == TEXT("partner"))
    {
        const int32 Index = PartnerIndex(Targets, Box.Box.Anchor.Partner);
        if (!Frame.Partners.IsValidIndex(Index) || !Frame.Partners[Index].bValid)
        {
            return false;
        }
        const int32 Bone = Targets.Partners[Index].Data->Pose.BoneNames.IndexOfByKey(Box.Bone);
        if (!Frame.Partners[Index].Bones.IsValidIndex(Bone))
        {
            return false;
        }
        Transform = Box.Local * Frame.Partners[Index].Bones[Bone] * Frame.Partners[Index].Component;
        return true;
    }
    if (!AnchorTransform(Box, Pose, Frame.MyPose, Transform))
    {
        return false;
    }
    if (Box.Box.Anchor.Kind != TEXT("floor") && !Targets.Partners.IsEmpty())
    {
        Transform = Transform * Frame.MyComponent;
    }
    return true;
}

bool JJAnimReviewTargets::DistancePoints(const FJJReviewResolvedTargets& Targets, const FJJReviewDistanceRule& Rule,
    const FJJReviewPoseData& Pose, const FJJReviewSceneFrame& Frame, FVector& MyPoint, FVector& PartnerPoint)
{
    const int32 Index = PartnerIndex(Targets, Rule.Partner);
    const int32 MyBone = Pose.BoneNames.IndexOfByKey(Rule.MyBone);
    if (!Frame.bValid || !Frame.Partners.IsValidIndex(Index) || !Frame.Partners[Index].bValid
        || !Frame.MyPose.ComponentTransforms.IsValidIndex(MyBone))
    {
        return false;
    }
    const int32 Bone = Targets.Partners[Index].Data->Pose.BoneNames.IndexOfByKey(Rule.PartnerBone);
    if (!Frame.Partners[Index].Bones.IsValidIndex(Bone))
    {
        return false;
    }
    MyPoint = Frame.MyComponent.TransformPosition(Frame.MyPose.ComponentTransforms[MyBone].ToTransform().GetLocation());
    PartnerPoint = Frame.Partners[Index].Component.TransformPosition(Frame.Partners[Index].Bones[Bone].GetLocation());
    return true;
}

bool JJAnimReviewTargets::Applies(const FJJReviewDistanceRule& Rule, int32 Frame)
{
    return Rule.StartFrame == -1 || (Frame >= Rule.StartFrame && Frame <= Rule.EndFrame);
}
