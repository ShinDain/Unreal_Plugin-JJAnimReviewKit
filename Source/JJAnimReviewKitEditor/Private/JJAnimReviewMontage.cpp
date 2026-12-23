#include "JJAnimReviewMontage.h"
#include "JJAnimReviewComparison.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewNotes.h"

namespace JJAnimReviewMontagePrivate
{
    constexpr double TimeTolerance = 1.e-4;

    bool SameTime(double A, double B)
    {
        return FMath::IsNearlyEqual(A, B, TimeTolerance);
    }

    void AddBoundary(TArray<FJJReviewMontageBoundary>& Result, const FJJReviewMontageBoundary& Boundary)
    {
        for (FJJReviewMontageBoundary& Existing : Result)
        {
            if (Existing.Before == Boundary.Before && Existing.After == Boundary.After
                && SameTime(Existing.BeforeTime, Boundary.BeforeTime) && SameTime(Existing.AfterTime, Boundary.AfterTime))
            {
                Existing.bReference &= Boundary.bReference;
                return;
            }
        }
        Result.Add(Boundary);
    }

    TArray<FTransform> Components(const FJJReviewPoseData& Pose, double Time, const FJJReviewRootPolicy& Policy)
    {
        TArray<FTransform> Result;
        FTransform RawRoot;
        FTransform LockedRoot;
        const bool bLock = JJAnimReviewTargets::RootLock(Policy, Pose, Time, RawRoot, LockedRoot);
        for (int32 Index = 0; Index < Pose.BoneNames.Num(); ++Index)
        {
            FTransform Transform = JJAnimReviewComparison::AtTime(Pose, Index, Time);
            if (bLock)
            {
                Transform = JJAnimReviewNotes::RebaseRoot(Transform, RawRoot, LockedRoot);
            }
            Result.Add(Transform);
        }
        return Result;
    }

    FQuat LocalRotation(const FJJReviewPoseData& Pose, const TArray<FTransform>& Components, int32 Bone)
    {
        const int32 Parent = Pose.ParentIndices[Bone];
        if (Components.IsValidIndex(Parent))
        {
            return Components[Bone].GetRelativeTransform(Components[Parent]).GetRotation();
        }
        return Components[Bone].GetRotation();
    }

    double Angle(const FQuat& A, const FQuat& B)
    {
        return FMath::RadiansToDegrees(A.AngularDistance(B));
    }
}

int32 JJAnimReviewMontage::SegmentAt(const FJJReviewMontageTrack& Track, double Time, bool bBefore)
{
    using namespace JJAnimReviewMontagePrivate;
    for (int32 Index = 0; Index < Track.Segments.Num(); ++Index)
    {
        const FJJReviewMontageSegment& Segment = Track.Segments[Index];
        if (bBefore)
        {
            if (Time > Segment.Start + TimeTolerance && Time <= Segment.End + TimeTolerance)
            {
                return Index;
            }
        }
        else if (Time >= Segment.Start - TimeTolerance && Time < Segment.End - TimeTolerance)
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

TArray<FJJReviewMontageBoundary> JJAnimReviewMontage::Boundaries(const FJJReviewMontageTrack& Track,
    const TArray<FJJReviewMontageSection>& Sections)
{
    using namespace JJAnimReviewMontagePrivate;
    TArray<FJJReviewMontageBoundary> Result;
    for (int32 Index = 0; Index < Track.Segments.Num(); ++Index)
    {
        const FJJReviewMontageSegment& Segment = Track.Segments[Index];
        if (Index > 0)
        {
            const FJJReviewMontageSegment& Previous = Track.Segments[Index - 1];
            FJJReviewMontageBoundary Boundary;
            Boundary.Before = Index - 1;
            Boundary.After = Index;
            Boundary.BeforeTime = Previous.End;
            Boundary.AfterTime = Segment.Start;
            Boundary.bGap = Segment.Start - Previous.End > 0.02;
            for (int32 Section = 1; Section < Sections.Num(); ++Section)
            {
                if (SameTime(Sections[Section].Start, Segment.Start)
                    && Sections[Section - 1].Next != Sections[Section].Name)
                {
                    Boundary.bReference = true;
                    break;
                }
            }
            AddBoundary(Result, Boundary);
        }
        if (Segment.Loops >= 2 && Segment.End > Segment.Start)
        {
            FJJReviewMontageBoundary Boundary;
            Boundary.Before = Index;
            Boundary.After = Index;
            Boundary.BeforeTime = Segment.Start + (Segment.End - Segment.Start) / Segment.Loops;
            Boundary.AfterTime = Boundary.BeforeTime;
            AddBoundary(Result, Boundary);
        }
    }

    for (int32 Index = 0; Index < Sections.Num(); ++Index)
    {
        const FJJReviewMontageSection& Section = Sections[Index];
        if (Section.Next.IsNone())
        {
            continue;
        }
        const int32 Next = Sections.IndexOfByPredicate([&](const FJJReviewMontageSection& Candidate)
        {
            return Candidate.Name == Section.Next;
        });
        if (Next == INDEX_NONE)
        {
            continue;
        }
        FJJReviewMontageBoundary Boundary;
        Boundary.BeforeTime = Section.End;
        Boundary.AfterTime = Sections[Next].Start;
        Boundary.Before = SegmentAt(Track, Boundary.BeforeTime, true);
        Boundary.After = SegmentAt(Track, Boundary.AfterTime, false);
        if (Next == Index + 1 && Boundary.Before != INDEX_NONE && Boundary.Before == Boundary.After)
        {
            continue;
        }
        if (Next == Index + 1 && Boundary.Before == INDEX_NONE && Boundary.After > 0)
        {
            const FJJReviewMontageSegment& Previous = Track.Segments[Boundary.After - 1];
            const FJJReviewMontageSegment& Following = Track.Segments[Boundary.After];
            if (Boundary.BeforeTime >= Previous.End - TimeTolerance
                && SameTime(Boundary.AfterTime, Following.Start))
            {
                continue;
            }
        }
        AddBoundary(Result, Boundary);
    }
    Result.StableSort([](const FJJReviewMontageBoundary& A, const FJJReviewMontageBoundary& B)
    {
        return A.BeforeTime < B.BeforeTime;
    });
    return Result;
}

FJJReviewMontageJump JJAnimReviewMontage::Compare(const FJJReviewPoseData& Before, double BeforeTime, double BeforeInnerTime,
    const FJJReviewRootPolicy& BeforeRoot, const FJJReviewPoseData& After, double AfterTime,
    double AfterInnerTime, const FJJReviewRootPolicy& AfterRoot, const TArray<FString>& IgnoredBones)
{
    using namespace JJAnimReviewMontagePrivate;
    const TArray<FTransform> A = Components(Before, BeforeTime, BeforeRoot);
    const TArray<FTransform> InnerA = Components(Before, BeforeInnerTime, BeforeRoot);
    const TArray<FTransform> B = Components(After, AfterTime, AfterRoot);
    const TArray<FTransform> InnerB = Components(After, AfterInnerTime, AfterRoot);

    FJJReviewMontageJump Result;
    for (int32 Index = 0; Index < Before.BoneNames.Num(); ++Index)
    {
        const FName Bone = Before.BoneNames[Index];
        const int32 Other = After.BoneNames.IndexOfByKey(Bone);
        if (Other == INDEX_NONE || JJAnimReviewFindings::IsIgnoredBone(Bone, IgnoredBones))
        {
            continue;
        }

        Result.bCompared = true;
        const FQuat RotationA = LocalRotation(Before, A, Index);
        const FQuat RotationB = LocalRotation(After, B, Other);
        const double RotationMotion = FMath::Max(Angle(RotationA, LocalRotation(Before, InnerA, Index)),
            Angle(RotationB, LocalRotation(After, InnerB, Other)));
        const double RotationJump = Angle(RotationA, RotationB) - RotationMotion;
        const double PositionMotion = FMath::Max(FVector::Distance(A[Index].GetLocation(), InnerA[Index].GetLocation()),
            FVector::Distance(B[Other].GetLocation(), InnerB[Other].GetLocation()));
        const double PositionJump = FVector::Distance(A[Index].GetLocation(), B[Other].GetLocation()) - PositionMotion;
        if (RotationJump > Result.Rotation)
        {
            Result.Rotation = RotationJump;
            Result.RotationBone = Bone;
        }
        if (PositionJump > Result.Position)
        {
            Result.Position = PositionJump;
            Result.PositionBone = Bone;
        }
    }
    return Result;
}

FString JJAnimReviewMontage::Markdown(const FJJReviewMontageReport& Report)
{
    FString Header = FString::Printf(TEXT("# Montage review %s\n%s\n길이 %.2f초 / 섹션 %d / 슬롯 %d / 기준 %.0fdeg, %.0fcm\n결과: 실패 %d · 통과 %d · 참고 %d · 비교 안 함 %d\n"),
        *Report.Name, *Report.Asset, Report.Duration, Report.Sections, Report.Slots, RotationThreshold, PositionThreshold,
        Report.Failures.Num(), Report.Passed, Report.References.Num(), Report.Skipped.Num());
    const FString Footer = TEXT("몽타주가 쓰는 클립의 검사는 클립마다 따로 실행한다.\n");
    TArray<FString> Lines;
    int32 TotalRows = 0;
    auto AddSection = [&](const FString& Title, const TArray<FString>& Rows)
    {
        Lines.Add(Title + TEXT("\n"));
        for (const FString& Row : Rows)
        {
            Lines.Add(TEXT("- ") + Row + TEXT("\n"));
            ++TotalRows;
        }
    };
    AddSection(TEXT("## 고칠 것"), Report.Failures);
    AddSection(TEXT("## 참고 (자동으로 이어지지 않는 섹션)"), Report.References);
    if (!Report.Skipped.IsEmpty())
    {
        AddSection(TEXT("## 비교 안 함"), Report.Skipped);
    }
    AddSection(TEXT("## 구성"), Report.Composition);
    AddSection(TEXT("## 노티파이"), Report.Notifies);

    constexpr int32 ByteBudget = 6000;
    constexpr int32 OmissionReserve = 80;
    while (FTCHARToUTF8(*Header).Length() + FTCHARToUTF8(*Footer).Length() + OmissionReserve > ByteBudget)
    {
        Header.LeftChopInline(1);
    }
    FString Result = Header;
    int32 ShownRows = 0;
    for (const FString& Line : Lines)
    {
        const FString Candidate = Result + Line;
        if (FTCHARToUTF8(*Candidate).Length() + FTCHARToUTF8(*Footer).Length() + OmissionReserve > ByteBudget)
        {
            break;
        }
        Result = Candidate;
        if (Line.StartsWith(TEXT("- ")))
        {
            ++ShownRows;
        }
    }
    if (ShownRows < TotalRows)
    {
        Result += FString::Printf(TEXT("- %d줄 생략\n"), TotalRows - ShownRows);
    }
    return Result + Footer;
}
