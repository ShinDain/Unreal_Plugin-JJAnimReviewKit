#pragma once

#include "JJAnimReviewTypes.h"
#include "JJAnimReviewWeaponTypes.generated.h"

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewWeaponShape
{
    GENERATED_BODY()

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FJJReviewVector StartCm;

    UPROPERTY()
    FJJReviewVector EndCm;

    UPROPERTY()
    double RadiusCm = 0.0;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewWeaponHold
{
    GENERATED_BODY()

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FString Kind;

    UPROPERTY()
    FString Bone;

    UPROPERTY()
    FJJReviewVector BoneOffsetCm;

    UPROPERTY()
    FJJReviewVector StartCm;

    UPROPERTY()
    FJJReviewVector EndCm;

    UPROPERTY()
    double RadiusCm = 0.0;

    UPROPERTY()
    double MaxCm = 3.0;

    UPROPERTY()
    double ReleaseCm = 12.0;

    UPROPERTY()
    FString Severity = TEXT("failed");

    UPROPERTY()
    TArray<FString> Clips;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewWeapon
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 1;

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FString Skeleton;

    UPROPERTY()
    FString Mesh;

    UPROPERTY()
    FString Bone;

    UPROPERTY()
    FJJReviewVector LocationCm;

    UPROPERTY()
    FJJReviewVector RotationDegrees;

    UPROPERTY()
    TArray<FString> Clips;

    UPROPERTY()
    TArray<FJJReviewWeaponShape> Shapes;

    UPROPERTY()
    TArray<FJJReviewWeaponHold> Holds;

    UPROPERTY()
    TArray<FString> IgnoredBones;

    UPROPERTY()
    double OverlapWarningCm = 5.0;

    UPROPERTY()
    double OverlapFailCm = 8.0;

    UPROPERTY()
    double FloorWarningCm = 3.0;
};
