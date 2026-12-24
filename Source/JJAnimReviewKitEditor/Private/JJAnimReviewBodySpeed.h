#pragma once

#include "JJAnimReviewTypes.h"

namespace JJAnimReviewBodySpeed
{
    struct FPeak
    {
        FName Bone;
        const TCHAR* PartName = nullptr;
        const TCHAR* Unit = nullptr;
        bool bLinear = false;
        bool bCanFail = false;
        double Limit = 0.0;
        double Speed = 0.0;
        int32 StartSample = INDEX_NONE;
        int32 EndSample = INDEX_NONE;
    };

    // Uses component-space samples in time order. An empty result means no usable window.
    TArray<FPeak> FindPeaks(const FJJReviewPoseData& Pose, int32 Count, const FString& Standard);
}
