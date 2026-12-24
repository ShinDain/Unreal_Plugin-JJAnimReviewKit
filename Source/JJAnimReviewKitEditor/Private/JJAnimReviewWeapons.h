#pragma once

#include "JJAnimReviewWeaponTypes.h"

struct FJJReviewCheckContext;

namespace JJAnimReviewWeapons
{
    bool Parse(const FString& Json, FJJReviewWeapon& Weapon, FString& Error);
    bool Load(const FString& Directory, TArray<FJJReviewWeapon>& Weapons, FString& Error);
    bool Matches(const FString& Value, const TArray<FString>& Patterns);
    void Filter(const FString& Asset, const FString& Skeleton, TArray<FJJReviewWeapon>& Weapons);
    bool IsCheck(const FString& Check);
    FString SummaryLine(const FString& TargetLine, const TArray<FJJReviewWeapon>& Weapons, bool bSettingsUnavailable = false);
    TArray<FJJReviewCheckResult> Evaluate(const FString& Asset, const TArray<FJJReviewWeapon>& Weapons,
        const FJJReviewPoseData& Pose, const FJJReviewCheckContext& Context, double GroundHeightCm);
}
