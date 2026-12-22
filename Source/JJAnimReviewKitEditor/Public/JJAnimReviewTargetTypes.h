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
struct JJANIMREVIEWKITEDITOR_API FJJReviewTargets
{
    GENERATED_BODY()

    UPROPERTY()
    int32 SchemaVersion = 1;

    UPROPERTY()
    FString Asset;

    UPROPERTY()
    TArray<FJJReviewBox> Boxes;

    UPROPERTY()
    TArray<FJJReviewBoxRule> Rules;
};
