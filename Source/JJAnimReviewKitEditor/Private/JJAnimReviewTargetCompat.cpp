#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewTargets.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "UObject/SoftObjectPath.h"

namespace JJAnimReviewTargetCompatPrivate
{
    bool ResolveSocket(USkeletalMesh* Mesh, USkeleton* Skeleton, FName Name, FName& Bone, FTransform& Local)
    {
        const USkeletalMeshSocket* Socket = Mesh ? Mesh->FindSocket(Name) : nullptr;
        if (!Socket && Skeleton)
        {
            Socket = Skeleton->FindSocket(Name);
        }
        if (Socket)
        {
            Bone = Socket->BoneName;
            Local = Socket->GetSocketLocalTransform();
            return true;
        }
        const FReferenceSkeleton* Ref = Mesh ? &Mesh->GetRefSkeleton() : (Skeleton ? &Skeleton->GetReferenceSkeleton() : nullptr);
        if (Ref && Ref->FindBoneIndex(Name) != INDEX_NONE)
        {
            Bone = Name;
            Local = FTransform::Identity;
            return true;
        }
        return false;
    }

    TSharedPtr<const FJJReviewPartnerPose> ResolvePartnerPose(const FJJReviewPartner& Partner,
        USkeletalMesh* MyMesh, FJJReviewPartnerCache* Cache)
    {
        const FString Key = Partner.Animation + TEXT("|") + Partner.Mesh
            + (Partner.Animation.IsEmpty() && Partner.Mesh.IsEmpty() && MyMesh ? TEXT("|") + MyMesh->GetPathName() : FString());
        if (Cache)
        {
            if (const auto* Found = Cache->Find(Key))
            {
                return *Found;
            }
        }
        auto Data = MakeShared<FJJReviewPartnerPose>();
        UAnimSequence* Anim = Partner.Animation.IsEmpty() ? nullptr : Cast<UAnimSequence>(FSoftObjectPath(Partner.Animation).TryLoad());
        USkeletalMesh* Mesh = nullptr;
        if (!Partner.Animation.IsEmpty() && !Anim)
        {
            Data->Error = TEXT("Missing AnimSequence: ") + Partner.Animation;
        }
        if (!Partner.Mesh.IsEmpty())
        {
            Mesh = Cast<USkeletalMesh>(FSoftObjectPath(Partner.Mesh).TryLoad());
        }
        else if (Anim)
        {
            Mesh = Anim->GetPreviewMesh();
            if (!Mesh && Anim->GetSkeleton())
            {
                Mesh = Anim->GetSkeleton()->GetPreviewMesh();
            }
        }
        else if (Partner.Animation.IsEmpty())
        {
            Mesh = MyMesh;
        }
        if (Data->Error.IsEmpty() && !Mesh)
        {
            Data->Error = TEXT("Missing partner skeletal mesh: ") + Partner.Mesh;
        }
        if (Mesh)
        {
            Data->MeshPath = Mesh->GetPathName();
        }
        if (Data->Error.IsEmpty())
        {
            const auto& Ref = Mesh->GetRefSkeleton();
            if (Anim)
            {
                if (!Anim->GetSkeleton())
                {
                    Data->Error = TEXT("Animation has no skeleton");
                }
                else
                {
                    for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
                    {
                        if (Anim->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(Ref.GetBoneName(Bone)) == INDEX_NONE)
                        {
                            Data->Error = TEXT("메시와 애니메이션이 맞지 않음: ") + Ref.GetBoneName(Bone).ToString();
                            break;
                        }
                    }
                }
                if (Data->Error.IsEmpty())
                {
                    TArray<double> Times;
                    if (JJAnimReviewEngineCompat::GetSourceTimes(Anim, Times, Data->Error))
                    {
                        JJAnimReviewEngineCompat::Sample(Anim, Times, Data->Pose, Data->Error, Mesh);
                    }
                    Data->RootPolicy = JJAnimReviewEngineCompat::RootPolicy(Anim, Mesh);
                }
            }
            else
            {
                auto& Sample = Data->Pose.Samples.AddDefaulted_GetRef();
                for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
                {
                    Data->Pose.BoneNames.Add(Ref.GetBoneName(Bone));
                    const int32 Parent = Ref.GetParentIndex(Bone);
                    Data->Pose.ParentIndices.Add(Parent);
                    FTransform Transform = Ref.GetRefBonePose()[Bone];
                    if (Parent != INDEX_NONE)
                    {
                        Transform = Transform * Sample.ComponentTransforms[Parent].ToTransform();
                    }
                    Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Transform));
                }
            }
            if (Data->Error.IsEmpty() && (Data->Pose.BoneNames.IsEmpty() || Data->Pose.Samples.IsEmpty()))
            {
                Data->Error = TEXT("Partner pose is empty");
            }
        }
        if (Cache)
        {
            Cache->Add(Key, Data);
        }
        return Data;
    }

    bool ResolveWeapon(UObject* Object, FName Socket, FTransform& Local)
    {
        if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Object))
        {
            if (Socket.IsNone())
            {
                return true;
            }
            if (const UStaticMeshSocket* Found = Mesh->FindSocket(Socket))
            {
                Local = FTransform(Found->RelativeRotation, Found->RelativeLocation, Found->RelativeScale);
                return true;
            }
        }
        else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Object))
        {
            if (Socket.IsNone())
            {
                return true;
            }
            FName Bone;
            if (!ResolveSocket(SkeletalMesh, SkeletalMesh->GetSkeleton(), Socket, Bone, Local))
            {
                return false;
            }
            const FReferenceSkeleton& Ref = SkeletalMesh->GetRefSkeleton();
            int32 Index = Ref.FindBoneIndex(Bone);
            if (Index == INDEX_NONE)
            {
                return false;
            }
            for (; Index != INDEX_NONE; Index = Ref.GetParentIndex(Index))
            {
                Local = Local * Ref.GetRefBonePose()[Index];
            }
            return true;
        }
        return false;
    }
}

FJJReviewResolvedTargets JJAnimReviewEngineCompat::ResolveTargets(UAnimSequence* Animation,
    const FJJReviewTargets& Targets, USkeletalMesh* OverrideMesh, FJJReviewPartnerCache* Cache)
{
    check(IsInGameThread());
    FJJReviewResolvedTargets Result;
    Result.Rules = Targets.Rules;
    Result.DistanceRules = Targets.DistanceRules;
    if (Targets.Boxes.IsEmpty() && Targets.Partners.IsEmpty())
    {
        return Result;
    }
    USkeleton* Skeleton = Animation ? Animation->GetSkeleton() : nullptr;
    USkeletalMesh* Mesh = OverrideMesh ? OverrideMesh : (Animation ? Animation->GetPreviewMesh() : nullptr);
    if (!Mesh && Skeleton)
    {
        Mesh = Skeleton->GetPreviewMesh();
    }
    Result.MyRootPolicy = RootPolicy(Animation, Mesh);
    for (const auto& Partner : Targets.Partners)
    {
        auto& Resolved = Result.Partners.AddDefaulted_GetRef();
        Resolved.Partner = Partner;
        Resolved.Data = JJAnimReviewTargetCompatPrivate::ResolvePartnerPose(Partner, Mesh, Cache);
        Resolved.Error = Resolved.Data->Error;
        if (Resolved.Error.IsEmpty() && Partner.Align != TEXT("offset"))
        {
            USkeletalMesh* SocketMesh = Mesh;
            USkeleton* SocketSkeleton = Skeleton;
            if (Partner.Align == TEXT("attach_me"))
            {
                SocketMesh = Cast<USkeletalMesh>(FSoftObjectPath(Resolved.Data->MeshPath).TryLoad());
                SocketSkeleton = SocketMesh ? SocketMesh->GetSkeleton() : nullptr;
            }
            if (!JJAnimReviewTargetCompatPrivate::ResolveSocket(SocketMesh, SocketSkeleton, Partner.Socket, Resolved.Bone, Resolved.SocketLocal))
            {
                Resolved.Error = TEXT("Missing attachment socket or bone: ") + Partner.Socket.ToString();
            }
            else if (Partner.Align == TEXT("attach_to_me") && Skeleton
                && Skeleton->GetReferenceSkeleton().FindBoneIndex(Resolved.Bone) == INDEX_NONE)
            {
                Resolved.Error = TEXT("Missing attachment bone: ") + Resolved.Bone.ToString();
            }
            else if (Partner.Align == TEXT("attach_me") && !Resolved.Data->Pose.BoneNames.Contains(Resolved.Bone))
            {
                Resolved.Error = TEXT("Missing attachment bone: ") + Resolved.Bone.ToString();
            }
        }
    }
    for (const FJJReviewBox& Box : Targets.Boxes)
    {
        auto& Resolved = Result.Boxes.AddDefaulted_GetRef();
        Resolved.Box = Box;
        if (Box.Anchor.Kind == TEXT("floor"))
        {
            continue;
        }
        if (Box.Anchor.Kind == TEXT("partner"))
        {
            const int32 Index = JJAnimReviewTargets::PartnerIndex(Result, Box.Anchor.Partner);
            if (!Result.Partners.IsValidIndex(Index) || !Result.Partners[Index].Error.IsEmpty())
            {
                Resolved.Error = TEXT("Unresolved partner: ") + Box.Anchor.Partner;
                if (Result.Partners.IsValidIndex(Index))
                {
                    Resolved.Error += TEXT(": ") + Result.Partners[Index].Error;
                }
                continue;
            }
            const auto& Partner = Result.Partners[Index];
            USkeletalMesh* PartnerMesh = Cast<USkeletalMesh>(FSoftObjectPath(Partner.Data->MeshPath).TryLoad());
            if (!JJAnimReviewTargetCompatPrivate::ResolveSocket(PartnerMesh, PartnerMesh ? PartnerMesh->GetSkeleton() : nullptr,
                Box.Anchor.Socket, Resolved.Bone, Resolved.Local) || !Partner.Data->Pose.BoneNames.Contains(Resolved.Bone))
            {
                Resolved.Error = TEXT("Missing anchor bone: ") + Box.Anchor.Socket.ToString();
            }
            continue;
        }
        if (!JJAnimReviewTargetCompatPrivate::ResolveSocket(Mesh, Skeleton, Box.Anchor.Socket, Resolved.Bone, Resolved.Local))
        {
            Resolved.Error = TEXT("Missing character socket or bone: ") + Box.Anchor.Socket.ToString();
            continue;
        }
        Resolved.WeaponLocal = Resolved.Local;
        if (Box.Anchor.Kind == TEXT("weapon"))
        {
            UObject* Weapon = FSoftObjectPath(Box.Anchor.WeaponMesh).TryLoad();
            FTransform WeaponSocket = FTransform::Identity;
            if (!JJAnimReviewTargetCompatPrivate::ResolveWeapon(Weapon, Box.Anchor.WeaponSocket, WeaponSocket))
            {
                Resolved.Error = TEXT("Missing weapon mesh or socket: ") + Box.Anchor.WeaponMesh + TEXT(" ") + Box.Anchor.WeaponSocket.ToString();
                continue;
            }
            Resolved.Local = WeaponSocket * Resolved.Local;
        }
    }
    return Result;
}

bool JJAnimReviewEngineCompat::PoseMapping(const USkeletalMesh* Mesh, const TArray<FName>& Names,
    TArray<int32>& Mapping, TArray<int32>& Parents)
{
    if (!Mesh)
    {
        return false;
    }
    const auto& Ref = Mesh->GetRefSkeleton();
    TArray<FName> MeshBones;
    Parents.Reset();
    for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
    {
        MeshBones.Add(Ref.GetBoneName(Bone));
        Parents.Add(Ref.GetParentIndex(Bone));
    }
    Mapping = JJAnimReviewNotes::MapGhostBones(MeshBones, Names);
    return Mapping.Num() == MeshBones.Num();
}

bool JJAnimReviewEngineCompat::ApplyLocalPose(UPoseableMeshComponent* Mesh, const TArray<int32>& Parents,
    const TArray<FTransform>& ComponentPose)
{
    if (!Mesh || !JJAnimReviewNotes::ComponentToLocalPose(Parents, ComponentPose, Mesh->BoneSpaceTransforms))
    {
        return false;
    }
    Mesh->RefreshBoneTransforms();
    return true;
}

bool JJAnimReviewEngineCompat::ApplyPartnerPose(UPoseableMeshComponent* Mesh, const FJJReviewPartnerPose& Data,
    const FJJReviewPartnerFrame& Frame)
{
    if (!Mesh || !Frame.bValid)
    {
        return false;
    }
    TArray<int32> Mapping;
    TArray<int32> Parents;
    if (!PoseMapping(Cast<USkeletalMesh>(Mesh->GetSkinnedAsset()), Data.Pose.BoneNames, Mapping, Parents))
    {
        return false;
    }
    TArray<FTransform> ComponentPose;
    ComponentPose.Reserve(Mapping.Num());
    for (int32 Index : Mapping)
    {
        if (!Frame.Bones.IsValidIndex(Index))
        {
            return false;
        }
        ComponentPose.Add(Frame.Bones[Index]);
    }
    return ApplyLocalPose(Mesh, Parents, ComponentPose);
}

UPoseableMeshComponent* JJAnimReviewEngineCompat::CreatePartnerMesh(const FString& Path, UObject* Outer)
{
    USkeletalMesh* Asset = Cast<USkeletalMesh>(FSoftObjectPath(Path).TryLoad());
    if (!Asset)
    {
        return nullptr;
    }
    auto* Mesh = NewObject<UPoseableMeshComponent>(Outer ? Outer : GetTransientPackage(), NAME_None, RF_Transient);
    Mesh->SetSkinnedAssetAndUpdate(Asset);
    Mesh->SetCastShadow(false);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->bSelectable = false;
    Mesh->PrimaryComponentTick.bCanEverTick = false;
    Mesh->SetComponentTickEnabled(false);
    return Mesh;
}

UMeshComponent* JJAnimReviewEngineCompat::CreateTargetWeapon(const FString& Path, UObject* Outer)
{
    UObject* Object = FSoftObjectPath(Path).TryLoad();
    UMeshComponent* Component = nullptr;
    UObject* Owner = Outer ? Outer : GetTransientPackage();
    if (UStaticMesh* Mesh = Cast<UStaticMesh>(Object))
    {
        auto* Static = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
        Static->SetStaticMesh(Mesh);
        Component = Static;
    }
    else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Object))
    {
        auto* Skeletal = NewObject<UPoseableMeshComponent>(Owner, NAME_None, RF_Transient);
        Skeletal->SetSkinnedAssetAndUpdate(SkeletalMesh);
        Component = Skeletal;
    }
    if (Component)
    {
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetCastShadow(false);
        Component->SetComponentTickEnabled(false);
        Component->bSelectable = false;
    }
    return Component;
}

