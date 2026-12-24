#include "JJAnimReviewFindings.h"
#include "JJAnimReviewTargets.h"
#include "JJAnimReviewWeapons.h"

namespace JJAnimReviewFindingsPrivate
{
    bool SameKey(const FJJReviewFinding& A, const FJJReviewFinding& B)
    {
        return A.Check == B.Check && A.Bone == B.Bone && A.Unit == B.Unit && A.Axis == B.Axis;
    }

    // Position of Finding among the present findings with its key, strongest first.
    // Only joint_range keeps several findings (one per range) under one key.
    int32 Rank(const TArray<FJJReviewFinding>& Findings, const FJJReviewFinding& Finding)
    {
        int32 Result = 0;
        for (const FJJReviewFinding& Item : Findings)
        {
            if (&Item == &Finding || !SameKey(Item, Finding) || Item.State == TEXT("gone"))
            {
                continue;
            }

            const bool bEarlierTie = Item.Measured == Finding.Measured && &Item < &Finding;
            if (Item.Measured > Finding.Measured || bEarlierTie)
            {
                ++Result;
            }
        }
        return Result;
    }

    const FJJReviewFinding* Find(const TArray<FJJReviewFinding>& Findings, const FJJReviewFinding& Key, int32 KeyRank)
    {
        return Findings.FindByPredicate([&](const FJJReviewFinding& Item)
        {
            return SameKey(Item, Key) && Item.State != TEXT("gone") && Rank(Findings, Item) == KeyRank;
        });
    }

    FString FirstSeen(const FJJReviewFinding& Finding, const FJJReviewBundle& Previous, int32 KeyRank)
    {
        const FJJReviewFinding* Stored = Find(Previous.Findings, Finding, KeyRank);
        if (Stored && !Stored->FirstSeenTake.IsEmpty())
        {
            return Stored->FirstSeenTake;
        }
        return Previous.Take;
    }
}

bool JJAnimReviewFindings::IsIgnoredBone(FName Bone, const TArray<FString>& Patterns)
{
    const FString Name = Bone.ToString();
    for (const FString& Pattern : Patterns)
    {
        if (Name.MatchesWildcard(Pattern, ESearchCase::IgnoreCase))
        {
            return true;
        }
    }
    return false;
}

TArray<FJJReviewFinding> JJAnimReviewFindings::Group(const TArray<FJJReviewCheckResult>& Checks)
{
    using namespace JJAnimReviewFindingsPrivate;
    TArray<FJJReviewFinding> Result;
    for (const FJJReviewCheckResult& Check : Checks)
    {
        if (Check.Bone.IsNone() || Check.Check == TEXT("take_difference")
            || (Check.Status != TEXT("failed") && Check.Status != TEXT("warning")))
        {
            continue;
        }
        FJJReviewFinding Key;
        Key.Check = Check.Check;
        Key.Bone = Check.Bone;
        Key.Unit = Check.Unit;
        if (Check.Check == TEXT("joint_limits"))
        {
            const int32 Start = Check.Message.Find(TEXT("axis="));
            if (Start != INDEX_NONE)
            {
                FString Axis = Check.Message.Mid(Start + 5);
                int32 End;
                if (Axis.FindChar(TEXT(' '), End))
                {
                    Axis.LeftInline(End);
                }
                Key.Axis = MoveTemp(Axis);
            }
        }
        if (Check.Check == TEXT("body_overlap"))
        {
            Key.Axis = Check.Message;
        }
        if (JJAnimReviewTargets::IsTargetCheck(Check.Check) && Check.Message.StartsWith(TEXT("target=")))
        {
            Key.Axis = Check.Message.Mid(7);
        }
        FJJReviewFinding* Finding = nullptr;
        if (Check.Check == TEXT("joint_range") || Check.Check == TEXT("body_speed") || Check.Check == TEXT("arm_still")
            || JJAnimReviewWeapons::IsCheck(Check.Check))
        {
            const int32 Details = Check.Message.Find(TEXT(" | "));
            Key.Axis = Details == INDEX_NONE ? Check.Message : Check.Message.Left(Details);
        }
        if (Check.Check != TEXT("joint_range"))
        {
            Finding = Result.FindByPredicate([&](const FJJReviewFinding& Item)
            {
                return SameKey(Item, Key);
            });
        }
        if (!Finding)
        {
            Finding = &Result.Add_GetRef(MoveTemp(Key));
        }
        if (Finding->RangeCount == 0 || Check.Measured > Finding->Measured)
        {
            Finding->Measured = Check.Measured;
            Finding->Threshold = Check.Threshold;
            Finding->PeakStartFrame = Check.StartFrame;
            Finding->PeakEndFrame = Check.EndFrame;
        }
        if (Finding->Severity != TEXT("failed"))
        {
            Finding->Severity = Check.Status;
        }
        ++Finding->RangeCount;
    }
    return Result;
}

bool JJAnimReviewFindings::IsWorse(double Current, double Baseline, const FString& Unit)
{
    const double MinimumDelta = Unit == TEXT("deg") ? 3.0 : 0.5;
    return Current > Baseline * 1.1 && Current - Baseline > MinimumDelta;
}

void JJAnimReviewFindings::Compare(TArray<FJJReviewFinding>& Current, const TArray<FJJReviewFinding>& Sources,
    const TArray<FJJReviewFinding>* Previous, const FJJReviewBundle* PreviousBundle, const FString& Take)
{
    using namespace JJAnimReviewFindingsPrivate;
    for (FJJReviewFinding& Finding : Current)
    {
        for (const FJJReviewFinding& Source : Sources)
        {
            if (SameKey(Finding, Source))
            {
                Finding.SourceMeasured = FMath::Max(Finding.SourceMeasured, Source.Measured);
            }
        }
        Finding.bInSource = Finding.SourceMeasured >= 0 && !IsWorse(Finding.Measured, Finding.SourceMeasured, Finding.Unit);
        Finding.FirstSeenTake = Take;
        if (!Previous || !PreviousBundle)
        {
            continue;
        }
        const int32 KeyRank = Rank(Current, Finding);
        const FJJReviewFinding* Prior = Find(*Previous, Finding, KeyRank);
        if (!Prior)
        {
            Finding.State = TEXT("new");
            continue;
        }
        Finding.PreviousMeasured = Prior->Measured;
        Finding.FirstSeenTake = FirstSeen(Finding, *PreviousBundle, KeyRank);
        if (IsWorse(Finding.Measured, Prior->Measured, Finding.Unit))
        {
            Finding.State = TEXT("worse");
        }
        else if (IsWorse(Prior->Measured, Finding.Measured, Finding.Unit))
        {
            Finding.State = TEXT("better");
        }
        else
        {
            Finding.State = TEXT("same");
        }
    }
    if (!Previous || !PreviousBundle)
    {
        return;
    }
    for (const FJJReviewFinding& Prior : *Previous)
    {
        // Report a vanished key once, with its strongest range.
        if (Find(Current, Prior, 0) || Rank(*Previous, Prior) > 0)
        {
            continue;
        }
        FJJReviewFinding Gone = Prior;
        Gone.State = TEXT("gone");
        Gone.PreviousMeasured = Prior.Measured;
        Gone.Measured = 0;
        Gone.RangeCount = 0;
        Gone.FirstSeenTake = FirstSeen(Prior, *PreviousBundle, 0);
        for (const FJJReviewFinding& Source : Sources)
        {
            if (SameKey(Gone, Source))
            {
                Gone.SourceMeasured = FMath::Max(Gone.SourceMeasured, Source.Measured);
            }
        }
        Gone.bInSource = Gone.SourceMeasured >= 0;
        Current.Add(MoveTemp(Gone));
    }
}

FString JJAnimReviewFindings::CheckStatus(const TArray<FJJReviewFinding>& Findings,
    const TArray<FJJReviewCheckResult>& Checks)
{
    FString Status = TEXT("passed");
    for (const FJJReviewFinding& Finding : Findings)
    {
        if (Finding.State == TEXT("gone") || Finding.bInSource)
        {
            continue;
        }
        if (Finding.Severity == TEXT("failed"))
        {
            return TEXT("failed");
        }
        if (Finding.Severity == TEXT("warning"))
        {
            Status = TEXT("warning");
        }
    }
    for (const FJJReviewCheckResult& Check : Checks)
    {
        if (!Check.Bone.IsNone() || Check.Check == TEXT("take_difference"))
        {
            continue;
        }
        if (Check.Status == TEXT("failed"))
        {
            return TEXT("failed");
        }
        if (Check.Status == TEXT("warning"))
        {
            Status = TEXT("warning");
        }
    }
    return Status;
}
