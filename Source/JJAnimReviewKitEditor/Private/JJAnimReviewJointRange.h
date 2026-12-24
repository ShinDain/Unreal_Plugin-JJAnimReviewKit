#pragma once

#include "JJAnimReviewTypes.h"

namespace JJAnimReviewJointRange
{
    struct FJoint
    {
        FName Bone;
        const TCHAR* Name = nullptr;
        const TCHAR* LowDirection = nullptr;
        const TCHAR* HighDirection = nullptr;
        int32 Minimum = 0;
        int32 Maximum = 0;
        bool bTightSlack = false;
        TArray<double> Angles;
    };

    // An empty reason means the reference and samples were measured.
    FString Measure(const FJJReviewPoseData& Pose, int32 Count, const FString& Standard,
        const TMap<FName, FTransform>& ReferencePose, TArray<FJoint>& Joints);

    FString DescribeDirection(const FJoint& Joint, bool bUpper);
}
