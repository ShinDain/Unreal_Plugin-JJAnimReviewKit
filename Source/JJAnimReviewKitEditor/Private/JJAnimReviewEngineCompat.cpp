#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewWeapons.h"

#include "Interfaces/IPluginManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimTypes.h"
#include "Animation/Skeleton.h"
#include "AnimPose.h"
#include "AnimationBlueprintLibrary.h"
#include "Misc/PackageName.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

namespace JJAnimReviewEngineCompatPrivate
{
    TArray<FTransform> ReferenceComponents(const FReferenceSkeleton& Reference)
    {
        TArray<FTransform> Result = Reference.GetRefBonePose();
        for (int32 Index = 0; Index < Result.Num(); ++Index)
        {
            const int32 Parent = Reference.GetParentIndex(Index);
            if (Parent != INDEX_NONE)
            {
                Result[Index] = Result[Index] * Result[Parent];
            }
        }
        return Result;
    }

    void AddLimbs(const FReferenceSkeleton& Reference, FJJReviewCheckContext& Context)
    {
        const TArray<FTransform> Components = ReferenceComponents(Reference);
        const TCHAR* Chains[][3] =
        {
            { TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l") },
            { TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r") },
            { TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l") },
            { TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r") }
        };
        for (const auto& Chain : Chains)
        {
            const int32 Upper = Reference.FindBoneIndex(FName(Chain[0]));
            const int32 Middle = Reference.FindBoneIndex(FName(Chain[1]));
            const int32 End = Reference.FindBoneIndex(FName(Chain[2]));
            if (Upper == INDEX_NONE || Middle == INDEX_NONE || End == INDEX_NONE)
            {
                continue;
            }

            FJJReviewLimb Limb;
            Limb.Upper = Reference.GetBoneName(Upper);
            Limb.Middle = Reference.GetBoneName(Middle);
            Limb.End = Reference.GetBoneName(End);
            const FVector U = Components[Middle].GetLocation() - Components[Upper].GetLocation();
            const FVector V = Components[End].GetLocation() - Components[Middle].GetLocation();
            Limb.ReferenceBendDegrees = JJAnimReviewChecks::BendDegrees(U, V);
            if (Limb.ReferenceBendDegrees >= 2)
            {
                const FVector Normal = Components[Middle].InverseTransformVectorNoScale(FVector::CrossProduct(U, V).GetSafeNormal());
                if (!Normal.IsNearlyZero())
                {
                    int32 AxisIndex = 0;
                    for (int32 Index = 1; Index < 3; ++Index)
                    {
                        if (FMath::Abs(Normal[Index]) > FMath::Abs(Normal[AxisIndex]))
                        {
                            AxisIndex = Index;
                        }
                    }
                    Limb.Axis[AxisIndex] = FMath::Sign(Normal[AxisIndex]);
                }
            }
            Context.Limbs.Add(Limb);
        }
    }

    void AddShape(TArray<FJJReviewBodyShape>& Shapes, const FVector& Center,
        const FVector& Axis, double HalfLength, double Radius)
    {
        if (Radius <= 0 || !FMath::IsFinite(Radius) || !FMath::IsFinite(HalfLength))
        {
            return;
        }
        FJJReviewBodyShape Shape;
        Shape.Start = Center - Axis * HalfLength;
        Shape.End = Center + Axis * HalfLength;
        Shape.Radius = Radius;
        Shapes.Add(Shape);
    }

    bool IsBodyPair(const FString& First, const FString& Second)
    {
        const FString Opposite = First.EndsWith(TEXT("_l")) ? TEXT("_r") : TEXT("_l");
        const bool bArm = First == TEXT("lowerarm_l") || First == TEXT("lowerarm_r")
            || First == TEXT("hand_l") || First == TEXT("hand_r");
        if (bArm)
        {
            return Second == TEXT("pelvis") || Second.StartsWith(TEXT("spine_")) || Second == TEXT("head")
                || Second == TEXT("thigh_l") || Second == TEXT("thigh_r")
                || Second == TEXT("calf_l") || Second == TEXT("calf_r")
                || Second == TEXT("upperarm") + Opposite || Second == TEXT("lowerarm") + Opposite
                || Second == TEXT("hand") + Opposite;
        }
        const bool bLeg = First == TEXT("calf_l") || First == TEXT("calf_r")
            || First == TEXT("foot_l") || First == TEXT("foot_r");
        return bLeg && (Second == TEXT("thigh") + Opposite || Second == TEXT("calf") + Opposite || Second == TEXT("foot") + Opposite);
    }

    TMap<int32, TArray<FJJReviewBodyShape>> GatherBodyShapes(const FReferenceSkeleton& Reference, const UPhysicsAsset& Physics)
    {
        TMap<int32, TArray<FJJReviewBodyShape>> ByBone;
        for (const USkeletalBodySetup* Body : Physics.SkeletalBodySetups)
        {
            if (!Body)
            {
                continue;
            }
            const int32 Bone = Reference.FindBoneIndex(Body->BoneName);
            if (Bone == INDEX_NONE)
            {
                continue;
            }
            TArray<FJJReviewBodyShape>& Shapes = ByBone.FindOrAdd(Bone);
            for (const FKSphylElem& Capsule : Body->AggGeom.SphylElems)
            {
                AddShape(Shapes, Capsule.Center, Capsule.Rotation.RotateVector(FVector::ZAxisVector), Capsule.Length * 0.5, Capsule.Radius);
            }
            for (const FKSphereElem& Sphere : Body->AggGeom.SphereElems)
            {
                AddShape(Shapes, Sphere.Center, FVector::ZeroVector, 0, Sphere.Radius);
            }
            for (const FKBoxElem& Box : Body->AggGeom.BoxElems)
            {
                const FVector Size(Box.X, Box.Y, Box.Z);
                int32 Longest = 0;
                for (int32 Index = 1; Index < 3; ++Index)
                {
                    if (Size[Index] > Size[Longest])
                    {
                        Longest = Index;
                    }
                }
                FVector Axis = FVector::ZeroVector;
                Axis[Longest] = 1;
                const double Radius = Size.GetMin() * 0.5;
                AddShape(Shapes, Box.Center, Box.Rotation.RotateVector(Axis),
                    FMath::Max(0.0, Size[Longest] * 0.5 - Radius), Radius);
            }
        }
        return ByBone;
    }

    void AddBodyPairs(const FReferenceSkeleton& Reference, const TMap<int32, TArray<FJJReviewBodyShape>>& ByBone,
        FJJReviewCheckContext& Context)
    {
        const TArray<FTransform> Components = ReferenceComponents(Reference);
        TArray<int32> Bones;
        ByBone.GetKeys(Bones);
        Bones.Sort();
        for (int32 First : Bones)
        {
            const FName FirstBone = Reference.GetBoneName(First);
            const FString FirstName = FirstBone.ToString().ToLower();
            for (int32 Second : Bones)
            {
                const FName SecondBone = Reference.GetBoneName(Second);
                const FString SecondName = SecondBone.ToString().ToLower();
                if (!IsBodyPair(FirstName, SecondName) || (Second < First && IsBodyPair(SecondName, FirstName)))
                {
                    continue;
                }
                FJJReviewBodyPair Pair;
                Pair.FirstBone = FirstBone;
                Pair.SecondBone = SecondBone;
                for (const FJJReviewBodyShape& A : ByBone.FindChecked(First))
                {
                    for (const FJJReviewBodyShape& B : ByBone.FindChecked(Second))
                    {
                        FJJReviewBodyShapePair Shapes;
                        Shapes.First = A;
                        Shapes.Second = B;
                        Shapes.ReferenceOverlap = FMath::Max(0.0,
                            JJAnimReviewChecks::OverlapDepth(A, Components[First], B, Components[Second]));
                        Pair.Shapes.Add(Shapes);
                    }
                }
                if (!Pair.Shapes.IsEmpty())
                {
                    Context.BodyPairs.Add(MoveTemp(Pair));
                }
            }
        }
    }
}

namespace JJAnimReviewEngineCompat
{
    bool LoadWeaponSettings(TArray<FJJReviewWeapon>& Weapons, FString& Error)
    {
        // A69: the settings live beside the plugin and are never written by the editor.
        const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("JJAnimReviewKit"));
        if (!Plugin)
        {
            Error = TEXT("Cannot resolve JJAnimReviewKit plugin directory");
            return false;
        }
        return JJAnimReviewWeapons::Load(Plugin->GetBaseDir() / TEXT("ReviewWeapons"), Weapons, Error);
    }

    void FilterWeaponSettings(const UAnimSequence* Animation, const FString& Asset, TArray<FJJReviewWeapon>& Weapons)
    {
        if (Animation && Animation->GetSkeleton())
        {
            JJAnimReviewWeapons::Filter(Asset, Animation->GetSkeleton()->GetPathName(), Weapons);
        }
        else
        {
            Weapons.Reset();
        }
    }

    FJJReviewCheckContext CheckContext(UAnimSequence* Animation, const FJJReviewProfileSettings& Profile,
        const FString& JointStandard, bool bGatherWeaponBody)
    {
        check(IsInGameThread());
        // A10: Read-only public preview mesh, socket and constraint metadata.
        FJJReviewCheckContext Result;
        Result.bLooping = Animation->bLoop;
        USkeletalMesh* Mesh = Animation->GetPreviewMesh();
        if (!Mesh)
        {
            Mesh = Animation->GetSkeleton()->GetPreviewMesh();
        }
        for (const FJJReviewSocketBonePair& Pair : Profile.SocketBonePairs)
        {
            const USkeletalMeshSocket* Socket = Mesh ? Mesh->FindSocket(Pair.Socket) : Animation->GetSkeleton()->FindSocket(Pair.Socket);
            if (Socket)
            {
                FJJReviewSocket Item;
                Item.Socket = Pair.Socket;
                Item.Parent = Socket->BoneName;
                Item.Target = Pair.Bone;
                Item.Local = Socket->GetSocketLocalTransform();
                Result.Sockets.Add(Item);
            }
        }
        const UPhysicsAsset* Physics = Mesh ? Mesh->GetPhysicsAsset() : nullptr;
        const FReferenceSkeleton& Reference = Animation->GetSkeleton()->GetReferenceSkeleton();
        // A54: reference skeleton bend axes and supported PhysicsAsset shapes.
        JJAnimReviewEngineCompatPrivate::AddLimbs(Reference, Result);
        if (Mesh && Physics)
        {
            const FReferenceSkeleton& MeshReference = Mesh->GetRefSkeleton();
            auto ByBone = JJAnimReviewEngineCompatPrivate::GatherBodyShapes(MeshReference, *Physics);
            JJAnimReviewEngineCompatPrivate::AddBodyPairs(MeshReference, ByBone, Result);
            if (bGatherWeaponBody)
            {
                Result.bHasWeaponPhysicsAsset = true;
                for (auto& Entry : ByBone)
                {
                    Result.WeaponBodyShapes.Add(MeshReference.GetBoneName(Entry.Key), MoveTemp(Entry.Value));
                }
            }
        }
        // A61: sample and reference transforms both use the animation's skeleton.
        Result.JointStandard = JointStandard;
        if (JointStandard != TEXT("none") && Profile.ForwardYawOffset == 90.0)
        {
            const TArray<FTransform> Components = JJAnimReviewEngineCompatPrivate::ReferenceComponents(Reference);
            Result.ReferencePose.Reserve(Components.Num());
            for (int32 Index = 0; Index < Components.Num(); ++Index)
            {
                Result.ReferencePose.Add(Reference.GetBoneName(Index), Components[Index]);
            }
        }
        if (Physics)
        {
            for (const UPhysicsConstraintTemplate* Template : Physics->ConstraintSetup)
            {
                if (!Template)
                {
                    continue;
                }
                const FConstraintInstance& C = Template->DefaultInstance;
                FJJReviewJoint Joint;
                Joint.Child = C.ConstraintBone1;
                Joint.Parent = C.ConstraintBone2;
                Joint.ChildFrame = C.GetRefFrame(EConstraintFrame::Frame1);
                Joint.ParentFrame = C.GetRefFrame(EConstraintFrame::Frame2);
                Joint.LimitsDegrees = FVector(C.GetAngularTwistLimit(), C.GetAngularSwing1Limit(), C.GetAngularSwing2Limit());
                auto Motion = [](EAngularConstraintMotion Value)
                {
                    if (Value == ACM_Free)
                    {
                        return 0;
                    }
                    return Value == ACM_Locked ? 2 : 1;
                };
                Joint.Motion = FIntVector(Motion(C.GetAngularTwistMotion()), Motion(C.GetAngularSwing1Motion()), Motion(C.GetAngularSwing2Motion()));
                Result.Joints.Add(Joint);
            }
            Result.Warnings.Add(TEXT("Joint limits use quaternion swing/twist projection, an approximation of the physics cone; verify borderline results."));
        }
        return Result;
    }

    bool NormalizeAssetPath(const FString& Input, FString& ObjectPath, FString& Error)
    {
        // A1: Accept package, object and export-text paths, never filesystem paths.
        FString Path = FPackageName::ExportTextPathToObjectPath(Input.TrimStartAndEnd());
        Path.ReplaceInline(TEXT("\\"), TEXT("/"));
        if (!Path.Contains(TEXT(".")))
        {
            Path += TEXT(".") + FPackageName::GetLongPackageAssetName(Path);
        }

        const FSoftObjectPath SoftPath(Path);
        if (!SoftPath.IsValid() || !SoftPath.GetSubPathString().IsEmpty()
            || !FPackageName::IsValidLongPackageName(SoftPath.GetLongPackageName()))
        {
            Error = TEXT("Expected a long AnimSequence asset path, e.g. /Game/Anims/Walk.Walk");
            return false;
        }
        ObjectPath = SoftPath.ToString();
        return true;
    }

    void CollectBetweenReviews()
    {
        // A58: Run has returned and released its local references and store lock.
        check(IsInGameThread());
        CollectGarbage(RF_NoFlags, true);
    }

    bool AnimationPackageExists(const FString& ObjectPath)
    {
        // A66: package lookup does not load the animation or its dependencies.
        return FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(ObjectPath));
    }

    UAnimSequence* LoadAnimation(const FString& ObjectPath, FString& Error)
    {
        check(IsInGameThread());
        UAnimSequence* Animation = LoadObject<UAnimSequence>(nullptr, *ObjectPath);
        if (!Animation || !Animation->GetSkeleton())
        {
            Error = TEXT("AnimSequence could not be loaded or has no skeleton: ") + ObjectPath;
            return nullptr;
        }
        return Animation;
    }

    bool ResolveProfile(UAnimSequence* Animation, const FString& ProfilePath,
        FJJReviewProfileSettings& Settings, bool& bEstimated, FString& Error, FString* ResolvedProfile)
    {
        check(IsInGameThread());
        bEstimated = false;
        if (ResolvedProfile)
        {
            *ResolvedProfile = ProfilePath;
        }
        const FReferenceSkeleton& Reference = Animation->GetSkeleton()->GetReferenceSkeleton();
        if (ProfilePath.IsEmpty())
        {
            // A34: same plugin-relative skeleton identity policy as bone groups.
            const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("JJAnimReviewKit"));
            if (!Plugin)
            {
                Error = TEXT("Cannot resolve JJAnimReviewKit plugin directory");
                return false;
            }
            const FString Skeleton = Animation->GetSkeleton()->GetPathName();
            const FString Relative = TEXT("ReviewProfiles/") + JJAnimReviewModel::AssetDirectoryKey(Skeleton) + TEXT(".json");
            const FString Filename = Plugin->GetBaseDir() / Relative;
            if (IFileManager::Get().FileExists(*Filename) || IFileManager::Get().DirectoryExists(*Filename))
            {
                FString Json;
                if (!FFileHelper::LoadFileToString(Json, *Filename)
                    || !JJAnimReviewModel::ProfileFromJson(Json, Skeleton, Settings, Error))
                {
                    Error = TEXT("Cannot load review profile: ") + Filename + TEXT(" ") + Error;
                    return false;
                }
                if (ResolvedProfile)
                {
                    *ResolvedProfile = Relative;
                }
                return true;
            }

            TArray<FName> Names;
            for (int32 Index = 0; Index < Reference.GetNum(); ++Index)
            {
                Names.Add(Reference.GetBoneName(Index));
            }
            Settings = FJJReviewProfileSettings::Estimate(Names);
            bEstimated = true;
            return true;
        }

        UJJAnimReviewProfile* Profile = LoadObject<UJJAnimReviewProfile>(nullptr, *ProfilePath);
        if (!Profile || Profile->Skeleton.LoadSynchronous() != Animation->GetSkeleton())
        {
            Error = TEXT("Explicit profile is missing or its skeleton does not match the animation");
            return false;
        }
        Settings = Profile->Settings;
        if (!JJAnimReviewModel::IsJointStandard(Settings.JointStandard))
        {
            Error = TEXT("Invalid profile jointStandard: ") + Settings.JointStandard;
            return false;
        }
        if (!Settings.Checks.Contains(TEXT("joint_range")) || !Settings.Checks.Contains(TEXT("body_speed"))
            || !Settings.Checks.Contains(TEXT("arm_still")))
        {
            const FJJReviewProfileSettings Defaults;
            for (const FName CheckName : { FName(TEXT("joint_range")), FName(TEXT("body_speed")), FName(TEXT("arm_still")) })
            {
                if (!Settings.Checks.Contains(CheckName))
                {
                    Settings.Checks.Add(CheckName, Defaults.Checks.FindChecked(CheckName));
                }
            }
        }
        for (const auto& Entry : Settings.Checks)
        {
            if (!Entry.Value.Severity.Equals(TEXT("failed"), ESearchCase::CaseSensitive)
                && !Entry.Value.Severity.Equals(TEXT("warning"), ESearchCase::CaseSensitive))
            {
                Error = TEXT("Invalid severity for ") + Entry.Key.ToString();
                return false;
            }
        }
        return true;
    }

    bool IsLooping(UAnimSequence* Animation)
    {
        check(IsInGameThread());
        // A35: use the source animation's own bLoop when evaluating its loop seam.
        return Animation->bLoop;
    }

    bool GetSourceTimes(UAnimSequence* Animation, TArray<double>& Times, FString& Error)
    {
        check(IsInGameThread());
        // A2: Full source-frame grid, independent of profile/capture/check limits.
        const FFrameRate Rate = Animation->GetSamplingFrameRate();
        const double Duration = Animation->GetPlayLength();
        const int32 Count = Animation->GetNumberOfSampledKeys();
        if (Rate.Numerator <= 0 || Rate.Denominator <= 0 || !FMath::IsFinite(Duration)
            || Duration < 0.0 || Count <= 0)
        {
            Error = TEXT("Invalid animation timing/source keys");
            return false;
        }
        Times.Reset(Count + 1);
        for (int32 Frame = 0; Frame < Count; ++Frame)
        {
            Times.Add(FMath::Min(Frame * Rate.AsInterval(), Duration));
        }
        if (!FMath::IsNearlyEqual(Times.Last(), Duration, 1.e-7))
        {
            Times.Add(Duration);
        }
        return true;
    }

    bool Sample(UAnimSequence* Animation, const TArray<double>& Times,
        FJJReviewPoseData& Output, FString& Error, USkeletalMesh* OptionalMesh)
    {
        check(IsInGameThread());
        Output = FJJReviewPoseData();
        if (!Animation || !Animation->GetSkeleton() || Times.IsEmpty())
        {
            Error = TEXT("Sampling requires animation, skeleton and sample times");
            return false;
        }

        const FFrameRate Rate = Animation->GetSamplingFrameRate();
        Output.DurationSeconds = Animation->GetPlayLength();
        Output.RateNumerator = Rate.Numerator;
        Output.RateDenominator = Rate.Denominator;
        if (Rate.Numerator <= 0 || Rate.Denominator <= 0)
        {
            Error = TEXT("Invalid sampling rate");
            return false;
        }

        FAnimPoseEvaluationOptions Options;
        Options.EvaluationType = EAnimDataEvalType::Raw;
        Options.bIncorporateRootMotionIntoPose = true;
        Options.bExtractRootMotion = false;
        Options.bEvaluateCurves = false;
        Options.OptionalSkeletalMesh = OptionalMesh;
        const FReferenceSkeleton& Reference = OptionalMesh ? OptionalMesh->GetRefSkeleton() : Animation->GetSkeleton()->GetReferenceSkeleton();
        if (Reference.GetNum() == 0)
        {
            Error = TEXT("Sampling requires a skeleton root bone");
            return false;
        }
        const FName RootBone = Reference.GetBoneName(0);
        FAnimPose ZeroPose;
        UAnimPoseExtensions::GetAnimPoseAtTime(Animation, 0.0, Options, ZeroPose);
        if (!UAnimPoseExtensions::IsValid(ZeroPose))
        {
            Error = TEXT("Cannot evaluate the Raw root pose at time zero");
            return false;
        }
        // A3: Both root motion and component poses come from the same Raw evaluation.
        const FTransform InitialRoot = UAnimPoseExtensions::GetBonePose(ZeroPose, RootBone, EAnimPoseSpaces::World);
        if (InitialRoot.ContainsNaN())
        {
            Error = TEXT("Initial Raw root contains a non-finite transform");
            return false;
        }
        double PreviousTime = -1.0;

        for (double Time : Times)
        {
            if (!FMath::IsFinite(Time) || Time < 0.0 || Time > Output.DurationSeconds || Time < PreviousTime)
            {
                Error = TEXT("Sample times must be finite, ordered and within the animation range");
                return false;
            }
            PreviousTime = Time;
            FAnimPose Pose;
            // A2: This public path uses CPU bone-container/compact-pose evaluation.
            UAnimPoseExtensions::GetAnimPoseAtTime(Animation, Time, Options, Pose);
            if (!UAnimPoseExtensions::IsValid(Pose))
            {
                Error = FString::Printf(TEXT("Pose evaluation failed at %.6f seconds"), Time);
                return false;
            }

            TArray<FName> Names;
            UAnimPoseExtensions::GetBoneNames(Pose, Names);
            if (Output.BoneNames.IsEmpty())
            {
                Output.BoneNames = Names;
                for (const FName Bone : Names)
                {
                    const int32 ReferenceIndex = Reference.FindBoneIndex(Bone);
                    const int32 ParentIndex = ReferenceIndex == INDEX_NONE ? INDEX_NONE : Reference.GetParentIndex(ReferenceIndex);
                    Output.ParentIndices.Add(ParentIndex == INDEX_NONE ? INDEX_NONE : Names.IndexOfByKey(Reference.GetBoneName(ParentIndex)));
                }
            }
            if (Names != Output.BoneNames)
            {
                Error = TEXT("Bone topology changed during sampling");
                return false;
            }

            FJJReviewPoseSample& Sample = Output.Samples.AddDefaulted_GetRef();
            Sample.TimeSeconds = Time;
            Sample.SourceFrame = FMath::RoundToInt(Time * Rate.AsDecimal());
            for (const FName Bone : Names)
            {
                // A2: EAnimPoseSpaces::World means component space in AnimPose.h.
                const FTransform& Transform = UAnimPoseExtensions::GetBonePose(Pose, Bone, EAnimPoseSpaces::World);
                if (Transform.ContainsNaN())
                {
                    Error = TEXT("Pose contains a non-finite transform");
                    return false;
                }
                Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Transform));
            }

            // A3: Cumulative change in the initial Raw root's coordinate frame.
            const FTransform& CurrentRoot = UAnimPoseExtensions::GetBonePose(Pose, RootBone, EAnimPoseSpaces::World);
            const FTransform Motion = CurrentRoot.GetRelativeTransform(InitialRoot);
            if (Motion.ContainsNaN())
            {
                Error = TEXT("Root motion contains a non-finite transform");
                return false;
            }
            Sample.RootMotion = FJJReviewTransform::FromTransform(Motion);
        }

        // A4: Read notify times without instantiating or firing notifies.
        TArray<FAnimNotifyEvent> Events;
        UAnimationBlueprintLibrary::GetAnimationNotifyEvents(Animation, Events);
        for (const FAnimNotifyEvent& Event : Events)
        {
            Output.NotifyTimesSeconds.Add(Event.GetTime());
        }
        Output.NotifyTimesSeconds.Sort();
        return true;
    }
}
