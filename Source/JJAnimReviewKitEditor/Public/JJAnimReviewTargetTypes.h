#pragma once

#include "JJAnimReviewTypes.h"
#include "JJAnimReviewTargetTypes.generated.h"

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewAnchor
{
    GENERATED_BODY()

    UPROPERTY()
    FString Kind = TEXT("floor");

    UPROPERTY()
    FName Socket;

    UPROPERTY()
    FString WeaponMesh;

    UPROPERTY()
    FName WeaponSocket;

    UPROPERTY()
    FString Partner;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewBox
{
    GENERATED_BODY()

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FJJReviewVector SizeCm;

    UPROPERTY()
    FJJReviewAnchor Anchor;

    UPROPERTY()
    FJJReviewVector LocationCm;

    UPROPERTY()
    FJJReviewVector RotationDegrees;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewBoxRule
{
    GENERATED_BODY()

    UPROPERTY()
    FString Box;

    UPROPERTY()
    FString Kind = TEXT("contact");

    UPROPERTY()
    TArray<FName> Bones;

    UPROPERTY()
    FString Face = TEXT("any");

    UPROPERTY()
    int32 StartFrame = -1;

    UPROPERTY()
    int32 EndFrame = -1;

    UPROPERTY()
    double RadiusCm = 2.0;

    UPROPERTY()
    double ToleranceCm = 2.0;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewPartner
{
    GENERATED_BODY()

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FString Mesh;

    UPROPERTY()
    FString Animation;

    UPROPERTY()
    double StartOffsetSeconds = 0;

    UPROPERTY()
    FString Align = TEXT("offset");

    UPROPERTY()
    FName Socket;

    UPROPERTY()
    FJJReviewVector LocationCm;

    UPROPERTY()
    FJJReviewVector RotationDegrees;

    UPROPERTY()
    bool bPositionOnly = false;

    UPROPERTY()
    FJJReviewVector MeshLocationCm;

    UPROPERTY()
    FJJReviewVector MeshRotationDegrees;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewDistanceRule
{
    GENERATED_BODY()

    UPROPERTY()
    FString Partner;

    UPROPERTY()
    FName MyBone;

    UPROPERTY()
    FName PartnerBone;

    UPROPERTY()
    int32 StartFrame = -1;

    UPROPERTY()
    int32 EndFrame = -1;

    UPROPERTY()
    double MaxCm = 5;
};

USTRUCT()
struct JJANIMREVIEWKITEDITOR_API FJJReviewTargets
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 2;

    UPROPERTY()
    FString Asset;

    UPROPERTY()
    TArray<FJJReviewBox> Boxes;

    UPROPERTY()
    TArray<FJJReviewBoxRule> Rules;

    UPROPERTY()
    TArray<FJJReviewPartner> Partners;

    UPROPERTY()
    TArray<FJJReviewDistanceRule> DistanceRules;
};
