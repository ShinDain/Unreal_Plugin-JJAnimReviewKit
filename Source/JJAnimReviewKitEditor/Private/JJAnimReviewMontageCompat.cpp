#include "JJAnimReviewMontage.h"
#include "JJAnimReviewEngineCompat.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "UObject/SoftObjectPath.h"

namespace JJAnimReviewMontageCompatPrivate
{
    struct FTrack
    {
        FJJReviewMontageTrack Data;
        TArray<const FAnimSegment*> Segments;
    };

    constexpr double TimeTolerance = 1.e-4;

    FTrack ReadTrack(const FSlotAnimationTrack& Slot)
    {
        FTrack Track;
        Track.Data.Slot = Slot.SlotName;
        for (const FAnimSegment& Segment : Slot.AnimTrack.AnimSegments)
        {
            Track.Segments.Add(&Segment);
        }
        Track.Segments.StableSort([](const FAnimSegment& A, const FAnimSegment& B)
        {
            return A.StartPos < B.StartPos;
        });

        for (const FAnimSegment* Segment : Track.Segments)
        {
            FJJReviewMontageSegment& Data = Track.Data.Segments.AddDefaulted_GetRef();
            Data.Start = Segment->StartPos;
            Data.End = Segment->GetEndPos();
            Data.ClipStart = Segment->AnimStartTime;
            Data.ClipEnd = Segment->AnimEndTime;
            Data.PlayRate = Segment->GetValidPlayRate();
            Data.Loops = Segment->LoopingCount;
            const UAnimSequenceBase* Asset = Segment->GetAnimReference().Get();
            Data.Clip = Asset ? Asset->GetName() : TEXT("(없음)");
            const UAnimSequence* Sequence = Cast<UAnimSequence>(Asset);
            if (!Sequence)
            {
                Data.SkipReason = Asset ? TEXT("AnimSequence가 아님") : TEXT("클립 에셋 없음");
                continue;
            }
            Data.FrameRate = Sequence->GetSamplingFrameRate().AsDecimal();
            if (Sequence->GetAdditiveAnimType() != AAT_None)
            {
                Data.SkipReason = TEXT("가산 클립");
            }
            else if (!Sequence->GetSkeleton() || Data.FrameRate <= 0 || Data.Loops <= 0
                || Data.ClipEnd <= Data.ClipStart || Data.ClipStart < 0
                || Data.ClipEnd > Sequence->GetPlayLength() + TimeTolerance)
            {
                Data.SkipReason = TEXT("클립 구간 또는 스켈레톤이 유효하지 않음");
            }
        }
        return Track;
    }

    // A55: use the engine conversion within a single cycle. Its exact loop seam
    // maps to the next start; explicitly choose the preceding end when needed.
    double ClipTime(const FAnimSegment& Segment, double TrackTime, bool bBefore)
    {
        const double Rate = Segment.GetValidPlayRate();
        const double Duration = Segment.AnimEndTime - Segment.AnimStartTime;
        if (Duration <= 0 || Segment.LoopingCount <= 0)
        {
            return Segment.AnimStartTime;
        }
        const double Cycle = Duration / FMath::Abs(Rate);
        const double Elapsed = FMath::Clamp(TrackTime - Segment.StartPos, 0.0, static_cast<double>(Segment.GetLength()));
        double Within = FMath::Fmod(Elapsed, Cycle);
        const bool bAtEnd = FMath::IsNearlyEqual(Elapsed, static_cast<double>(Segment.GetLength()), TimeTolerance);
        if (bAtEnd || (bBefore && Elapsed > TimeTolerance
            && (Within <= TimeTolerance || Cycle - Within <= TimeTolerance)))
        {
            return Rate > 0 ? Segment.AnimEndTime : Segment.AnimStartTime;
        }
        if (Within <= TimeTolerance || Cycle - Within <= TimeTolerance)
        {
            return Rate > 0 ? Segment.AnimStartTime : Segment.AnimEndTime;
        }

        FAnimSegment SingleCycle = Segment;
        SingleCycle.StartPos = 0;
        SingleCycle.LoopingCount = 1;
        return FMath::Clamp(static_cast<double>(SingleCycle.ConvertTrackPosToAnimPos(static_cast<float>(Within))),
            static_cast<double>(Segment.AnimStartTime), static_cast<double>(Segment.AnimEndTime));
    }

    bool SampleSide(const FAnimSegment& Segment, double TrackTime, bool bBefore, USkeletalMesh* Mesh,
        FJJReviewPoseData& Pose, FJJReviewRootPolicy& Policy, double& Time, double& Inner, FString& Error)
    {
        UAnimSequence* Sequence = Cast<UAnimSequence>(Segment.GetAnimReference().Get());
        if (!Sequence)
        {
            Error = TEXT("AnimSequence가 아님");
            return false;
        }
        const double Duration = Sequence->GetPlayLength();
        Time = FMath::Clamp(ClipTime(Segment, TrackTime, bBefore), 0.0, Duration);
        const double Direction = (bBefore ? -1.0 : 1.0) * FMath::Sign(Segment.GetValidPlayRate());
        Inner = FMath::Clamp(Time + Direction / 30.0,
            FMath::Clamp(static_cast<double>(Segment.AnimStartTime), 0.0, Duration),
            FMath::Clamp(static_cast<double>(Segment.AnimEndTime), 0.0, Duration));
        TArray<double> Times = { 0.0, Time, Inner };
        Times.Sort();
        for (int32 Index = Times.Num() - 1; Index > 0; --Index)
        {
            if (Times[Index] == Times[Index - 1])
            {
                Times.RemoveAt(Index);
            }
        }
        Policy = JJAnimReviewEngineCompat::RootPolicy(Sequence, Mesh);
        return JJAnimReviewEngineCompat::Sample(Sequence, Times, Pose, Error, Mesh);
    }

    FString ClipFrame(const FJJReviewMontageSegment& Segment, const FAnimSegment& Source, double Time, bool bBefore)
    {
        if (Segment.FrameRate <= 0)
        {
            return Segment.Clip + TEXT(" (프레임 없음)");
        }
        return FString::Printf(TEXT("%s %df"), *Segment.Clip, FMath::RoundToInt(ClipTime(Source, Time, bBefore) * Segment.FrameRate));
    }

    bool CompareBoundary(const FTrack& Track, const FJJReviewMontageBoundary& Boundary,
        USkeletalMesh* Mesh, const FJJReviewProfileSettings& Profile, FJJReviewMontageReport& Report, FString& Error)
    {
        FString Line = FString::Printf(TEXT("%s %.2f초"), *Track.Data.Slot.ToString(), Boundary.BeforeTime);
        if (!FMath::IsNearlyEqual(Boundary.BeforeTime, Boundary.AfterTime, TimeTolerance))
        {
            Line += FString::Printf(TEXT(" → %.2f초"), Boundary.AfterTime);
        }
        if (!Track.Data.Segments.IsValidIndex(Boundary.Before) || !Track.Data.Segments.IsValidIndex(Boundary.After))
        {
            Report.Skipped.Add(Line + TEXT(": 경계에 재생 클립 없음"));
            return true;
        }

        const FJJReviewMontageSegment& Before = Track.Data.Segments[Boundary.Before];
        const FJJReviewMontageSegment& After = Track.Data.Segments[Boundary.After];
        const FAnimSegment& BeforeSource = *Track.Segments[Boundary.Before];
        const FAnimSegment& AfterSource = *Track.Segments[Boundary.After];
        Line += TEXT(" ") + ClipFrame(Before, BeforeSource, Boundary.BeforeTime, true)
            + TEXT(" → ") + ClipFrame(After, AfterSource, Boundary.AfterTime, false);
        if (!Before.SkipReason.IsEmpty() || !After.SkipReason.IsEmpty())
        {
            Report.Skipped.Add(Line + TEXT(": ") + Before.SkipReason
                + (!Before.SkipReason.IsEmpty() && !After.SkipReason.IsEmpty() ? TEXT(" / ") : TEXT("")) + After.SkipReason);
            return true;
        }
        if (Boundary.bGap)
        {
            Line += FString::Printf(TEXT(": 빈 구간 %.3f초"), Boundary.AfterTime - Boundary.BeforeTime);
            (Boundary.bReference ? Report.References : Report.Failures).Add(Line);
            return true;
        }

        FJJReviewPoseData BeforePose;
        FJJReviewPoseData AfterPose;
        FJJReviewRootPolicy BeforeRoot;
        FJJReviewRootPolicy AfterRoot;
        double BeforeTime;
        double BeforeInner;
        double AfterTime;
        double AfterInner;
        if (!SampleSide(BeforeSource, Boundary.BeforeTime, true, Mesh, BeforePose, BeforeRoot, BeforeTime, BeforeInner, Error)
            || !SampleSide(AfterSource, Boundary.AfterTime, false, Mesh, AfterPose, AfterRoot, AfterTime, AfterInner, Error))
        {
            Error = Line + TEXT(": ") + Error;
            return false;
        }
        const FJJReviewMontageJump Jump = JJAnimReviewMontage::Compare(BeforePose, BeforeTime, BeforeInner,
            BeforeRoot, AfterPose, AfterTime, AfterInner, AfterRoot, Profile.IgnoredBones);
        if (!Jump.bCompared)
        {
            Report.Skipped.Add(Line + TEXT(": 비교할 공통 본 없음"));
            return true;
        }
        const bool bRotation = Jump.Rotation > JJAnimReviewMontage::RotationThreshold;
        const bool bPosition = Jump.Position > JJAnimReviewMontage::PositionThreshold;
        if (bRotation)
        {
            Line += FString::Printf(TEXT(": 회전 %s %.1fdeg"), *Jump.RotationBone.ToString(), Jump.Rotation);
        }
        if (bPosition)
        {
            Line += FString::Printf(TEXT("%s위치 %s %.1fcm"), bRotation ? TEXT(", ") : TEXT(": "),
                *Jump.PositionBone.ToString(), Jump.Position);
        }

        if (Boundary.bReference)
        {
            Report.References.Add(Line);
        }
        else if (bRotation || bPosition)
        {
            Report.Failures.Add(Line);
        }
        else
        {
            ++Report.Passed;
        }
        return true;
    }

    struct FNotify
    {
        double Time = 0;
        FString Name;
        bool bEnd = false;
    };

    void AddNotifies(const UAnimMontage* Montage, const TArray<FTrack>& Tracks, FJJReviewMontageReport& Report)
    {
        TArray<FNotify> Notifies;
        for (const FAnimNotifyEvent& Event : Montage->Notifies)
        {
            const FString Name = Event.NotifyName.ToString();
            const double Start = Event.GetTime();
            const double Duration = Event.GetDuration();
            Notifies.Add({ Start, Duration > 0 ? Name + TEXT(" (시작)") : Name, false });
            if (Duration > 0)
            {
                Notifies.Add({ Start + Duration, Name + TEXT(" (끝)"), true });
            }
        }
        Notifies.StableSort([](const FNotify& A, const FNotify& B)
        {
            return A.Time < B.Time;
        });
        for (const FNotify& Notify : Notifies)
        {
            FString Line = FString::Printf(TEXT("%.2f초 %s: "), Notify.Time, *Notify.Name);
            FString Clip = TEXT("재생 클립 없음");
            if (!Tracks.IsEmpty())
            {
                const FTrack& First = Tracks[0];
                int32 Index = JJAnimReviewMontage::SegmentAt(First.Data, Notify.Time, Notify.bEnd);
                bool bBefore = Notify.bEnd;
                if (Index == INDEX_NONE)
                {
                    bBefore = !bBefore;
                    Index = JJAnimReviewMontage::SegmentAt(First.Data, Notify.Time, bBefore);
                }
                if (First.Data.Segments.IsValidIndex(Index))
                {
                    Clip = ClipFrame(First.Data.Segments[Index], *First.Segments[Index], Notify.Time, bBefore);
                }
            }
            Report.Notifies.Add(Line + Clip);
        }
    }
}

UAnimMontage* JJAnimReviewMontageCompat::LoadMontage(const FString& Asset)
{
    check(IsInGameThread());
    return Cast<UAnimMontage>(FSoftObjectPath(Asset).TryLoad());
}

bool JJAnimReviewMontageCompat::Review(UAnimMontage* Montage, const FString& ProfilePath,
    FJJReviewMontageReport& Report, FString& Error)
{
    using namespace JJAnimReviewMontageCompatPrivate;
    check(IsInGameThread());
    Report.Name = Montage->GetName();
    Report.Asset = Montage->GetPathName();
    Report.Duration = Montage->GetPlayLength();
    Report.Slots = Montage->SlotAnimTracks.Num();

    USkeletalMesh* Mesh = Montage->GetPreviewMesh();
    if (!Mesh && Montage->GetSkeleton())
    {
        Mesh = Montage->GetSkeleton()->GetPreviewMesh();
    }
    TArray<FTrack> Tracks;
    UAnimSequence* FirstClip = nullptr;
    for (const FSlotAnimationTrack& Slot : Montage->SlotAnimTracks)
    {
        FTrack Track = ReadTrack(Slot);
        for (int32 Index = 0; Index < Track.Segments.Num(); ++Index)
        {
            const FJJReviewMontageSegment& Segment = Track.Data.Segments[Index];
            if (!FirstClip)
            {
                UAnimSequence* Sequence = Cast<UAnimSequence>(Track.Segments[Index]->GetAnimReference().Get());
                if (Sequence && Sequence->GetSkeleton())
                {
                    FirstClip = Sequence;
                }
            }
            Report.Composition.Add(FString::Printf(TEXT("%s: %.2f–%.2f %s [%d–%df] x%.2f (반복 %d)"),
                *Slot.SlotName.ToString(), Segment.Start, Segment.End, *Segment.Clip,
                FMath::RoundToInt(Segment.ClipStart * Segment.FrameRate), FMath::RoundToInt(Segment.ClipEnd * Segment.FrameRate),
                Segment.PlayRate, Segment.Loops));
        }
        Tracks.Add(MoveTemp(Track));
    }
    FJJReviewProfileSettings Profile;
    bool bEstimated = false;
    if (FirstClip)
    {
        if (!JJAnimReviewEngineCompat::ResolveProfile(FirstClip, ProfilePath, Profile, bEstimated, Error))
        {
            return false;
        }
    }
    else if (!ProfilePath.IsEmpty())
    {
        Error = TEXT("프로필을 확인할 AnimSequence가 없습니다.");
        return false;
    }

    TArray<FJJReviewMontageSection> Sections;
    for (int32 Index = 0; Index < Montage->CompositeSections.Num(); ++Index)
    {
        const FCompositeSection& Source = Montage->CompositeSections[Index];
        float Start;
        float End;
        Montage->GetSectionStartAndEndTime(Index, Start, End);
        Sections.Add({ Source.SectionName, Source.NextSectionName, Start, End });
    }
    Sections.StableSort([](const FJJReviewMontageSection& A, const FJJReviewMontageSection& B)
    {
        return A.Start < B.Start;
    });
    Report.Sections = Sections.Num();
    TArray<FString> SectionLines;
    for (const FJJReviewMontageSection& Section : Sections)
    {
        SectionLines.Add(FString::Printf(TEXT("%s %.2f → %s"), *Section.Name.ToString(), Section.Start, *Section.Next.ToString()));
    }
    Report.Composition.Add(TEXT("섹션: ") + FString::Join(SectionLines, TEXT(", ")));

    for (const FTrack& Track : Tracks)
    {
        for (const FJJReviewMontageBoundary& Boundary : JJAnimReviewMontage::Boundaries(Track.Data, Sections))
        {
            if (!CompareBoundary(Track, Boundary, Mesh, Profile, Report, Error))
            {
                return false;
            }
        }
    }
    AddNotifies(Montage, Tracks, Report);
    return true;
}
