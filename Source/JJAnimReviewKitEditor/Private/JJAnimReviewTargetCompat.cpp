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
    const FJJReviewTargets& Targets, USkeletalMesh* OverrideMesh)
{
    check(IsInGameThread());
    FJJReviewResolvedTargets Result;
    Result.Rules = Targets.Rules;
    if (Targets.Boxes.IsEmpty())
    {
        return Result;
    }
    USkeleton* Skeleton = Animation ? Animation->GetSkeleton() : nullptr;
    USkeletalMesh* Mesh = OverrideMesh ? OverrideMesh : (Animation ? Animation->GetPreviewMesh() : nullptr);
    if (!Mesh && Skeleton)
    {
        Mesh = Skeleton->GetPreviewMesh();
    }
    for (const FJJReviewBox& Box : Targets.Boxes)
    {
        auto& Resolved = Result.Boxes.AddDefaulted_GetRef();
        Resolved.Box = Box;
        if (Box.Anchor.Kind == TEXT("floor"))
        {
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

