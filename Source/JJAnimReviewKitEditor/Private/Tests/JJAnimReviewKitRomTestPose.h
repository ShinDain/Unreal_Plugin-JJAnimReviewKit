#pragma once

// Test-only helpers shared by the R14 (joint_range) and R15 (body_speed) tests.

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "HAL/FileManager.h"
#include "JJAnimReviewChecks.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace JJAnimReviewKitRomTestPose
{
    // Component-space transforms by bone name.
    using FRomBones = TMap<FName, FTransform>;

    // A T pose facing +Y with identity rotations: every joint_range angle is zero.
    inline FRomBones RomRest()
    {
        FRomBones Bones;
        auto Add = [&Bones](const FString& Name, const FVector& Position)
        {
            Bones.Add(FName(*Name), FTransform(Position));
        };
        Add(TEXT("pelvis"), FVector(0, 0, 100));
        Add(TEXT("spine_05"), FVector(0, 0, 140));
        Add(TEXT("head"), FVector(0, 0, 165));
        for (const double Side : { 1.0, -1.0 })
        {
            const FString Suffix = Side > 0 ? TEXT("_l") : TEXT("_r");
            Add(TEXT("upperarm") + Suffix, FVector(20 * Side, 0, 150));
            Add(TEXT("lowerarm") + Suffix, FVector(50 * Side, 0, 150));
            Add(TEXT("hand") + Suffix, FVector(75 * Side, 0, 150));
            Add(TEXT("thigh") + Suffix, FVector(10 * Side, 0, 95));
            Add(TEXT("calf") + Suffix, FVector(10 * Side, 0, 52));
            Add(TEXT("foot") + Suffix, FVector(10 * Side, 0, 8));
        }
        return Bones;
    }

    inline TArray<FName> RomNames(std::initializer_list<const TCHAR*> Names)
    {
        TArray<FName> Result;
        for (const TCHAR* Name : Names)
        {
            Result.Add(FName(Name));
        }
        return Result;
    }

    // Rotates the named bones about the pivot bone by Degrees around Axis.
    inline FRomBones RomTurn(const FRomBones& Source, const TArray<FName>& Names, FName Pivot, const FVector& Axis, double Degrees)
    {
        FRomBones Result = Source;
        const FQuat Turn(Axis.GetSafeNormal(), FMath::DegreesToRadians(Degrees));
        const FVector Center = Source.FindChecked(Pivot).GetLocation();
        for (const FName Name : Names)
        {
            if (const FTransform* Bone = Source.Find(Name))
            {
                Result.Add(Name, FTransform(Turn * Bone->GetRotation(), Center + Turn.RotateVector(Bone->GetLocation() - Center)));
            }
        }
        return Result;
    }

    inline FRomBones RomMove(const FRomBones& Source, const FVector& Delta, const TArray<FName>* Only = nullptr)
    {
        FRomBones Result = Source;
        for (auto& Entry : Result)
        {
            if (!Only || Only->Contains(Entry.Key))
            {
                Entry.Value.AddToTranslation(Delta);
            }
        }
        return Result;
    }

    inline FJJReviewPoseData RomPose(const TArray<FRomBones>& Frames, const TArray<double>& Times, int32 Rate = 30, int32 FirstFrame = 0)
    {
        FJJReviewPoseData Pose;
        Pose.RateNumerator = Rate;
        Pose.RateDenominator = 1;
        const FRomBones Rest = RomRest();
        for (const auto& Entry : Rest)
        {
            Pose.BoneNames.Add(Entry.Key);
            Pose.ParentIndices.Add(INDEX_NONE);
        }
        for (int32 Index = 0; Index < Frames.Num(); ++Index)
        {
            FJJReviewPoseSample Sample;
            Sample.SourceFrame = FirstFrame + Index;
            Sample.TimeSeconds = Times[Index];
            for (const FName Name : Pose.BoneNames)
            {
                Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Frames[Index].FindChecked(Name)));
            }
            Sample.RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
            Pose.Samples.Add(Sample);
        }
        Pose.DurationSeconds = Times.IsEmpty() ? 0 : Times.Last();
        return Pose;
    }

    inline TArray<double> RomTimes(int32 Count, int32 Rate)
    {
        TArray<double> Times;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            Times.Add(static_cast<double>(Index) / Rate);
        }
        return Times;
    }

    inline FJJReviewPoseData RomClip(const TArray<FRomBones>& Frames, int32 Rate = 30)
    {
        return RomPose(Frames, RomTimes(Frames.Num(), Rate), Rate);
    }

    inline FJJReviewProfileSettings RomOnly(std::initializer_list<const TCHAR*> Checks)
    {
        const FJJReviewProfileSettings Default;
        FJJReviewProfileSettings Result;
        Result.ForwardYawOffset = 90.0;
        Result.Checks.Reset();
        for (const TCHAR* Check : Checks)
        {
            Result.Checks.Add(Check, Default.Checks.FindChecked(Check));
        }
        return Result;
    }

    inline FJJReviewCheckContext RomContext(const TCHAR* Standard = TEXT("female"), const FRomBones& Reference = RomRest())
    {
        FJJReviewCheckContext Context;
        Context.JointStandard = Standard;
        Context.ReferencePose = Reference;
        return Context;
    }

    inline TArray<FJJReviewCheckResult> RomFlagged(const TArray<FJJReviewCheckResult>& Rows)
    {
        return Rows.FilterByPredicate([](const FJJReviewCheckResult& Row)
        {
            return !Row.Bone.IsNone();
        });
    }

    inline FString RomRows(const TArray<FJJReviewCheckResult>& Rows)
    {
        TArray<FString> Lines;
        for (const FJJReviewCheckResult& Row : Rows)
        {
            Lines.Add(FString::Printf(TEXT("%s %s %s %.4f/%.1f %d-%d %s"), *Row.Check, *Row.Status, *Row.Bone.ToString(),
                Row.Measured, Row.Threshold, Row.StartFrame, Row.EndFrame, *Row.Message));
        }
        return Lines.IsEmpty() ? FString(TEXT("(none)")) : FString::Join(Lines, TEXT("; "));
    }

    inline TSharedPtr<FJsonObject> RomReadJson(const FString& Path)
    {
        FString Json;
        TSharedPtr<FJsonObject> Object;
        if (FFileHelper::LoadFileToString(Json, *Path))
        {
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        }
        return Object;
    }

    // -JJRomGolden=<folder with rom_<body>.json and speed_<body>.json written by the python scripts>.
    inline bool RomGoldenFolder(FString& Folder)
    {
        return FParse::Value(FCommandLine::Get(), TEXT("JJRomGolden="), Folder);
    }

    // The same take the script read. Read only.
    inline bool RomStoredPose(const FString& Clip, int32 Take, FJJReviewPoseData& Pose, FString& Asset, FString& Error)
    {
        const FString Root = FPaths::ProjectSavedDir() / TEXT("JJAnimReview");
        TArray<FString> Directories;
        IFileManager::Get().FindFiles(Directories, *(Root / Clip + TEXT("_*")), false, true);
        Directories.RemoveAll([&Clip](const FString& Name)
        {
            return Name.Len() != Clip.Len() + 7;
        });
        Directories.Sort();
        if (Directories.IsEmpty())
        {
            Error = TEXT("No record folder");
            return false;
        }
        const FString Folder = Root / Directories.Last() / FString::Printf(TEXT("take_%d"), Take);
        FString Json;
        if (!FFileHelper::LoadFileToString(Json, *(Folder / TEXT("pose.json"))) || !JJAnimReviewModel::FromJson(Json, Pose, Error))
        {
            return false;
        }
        const TSharedPtr<FJsonObject> Review = RomReadJson(Folder / TEXT("review.json"));
        return Review && Review->TryGetStringField(TEXT("asset"), Asset);
    }
}
