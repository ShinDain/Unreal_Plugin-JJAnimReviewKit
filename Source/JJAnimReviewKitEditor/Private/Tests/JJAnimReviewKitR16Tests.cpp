#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "JJAnimReviewChecks.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace JJAnimReviewKitR16TestsPrivate
{
    constexpr EAutomationTestFlags R16TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R16Idle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");

    // Body turns the whole skeleton. ArmOnly turns the left arm relative to it.
    struct FR16Frame
    {
        FQuat Body = FQuat::Identity;
        FQuat ArmOnly = FQuat::Identity;
    };

    // An arm and a leg of the same shape, both bent 40 degrees in XY.
    FJJReviewPoseData R16Pose(const TArray<FR16Frame>& Frames, int32 Rate, bool bTrunks = true)
    {
        FJJReviewPoseData Pose;
        Pose.RateNumerator = Rate;
        Pose.RateDenominator = 1;
        Pose.BoneNames = { TEXT("root"), bTrunks ? TEXT("pelvis") : TEXT("a"), bTrunks ? TEXT("spine_05") : TEXT("b"),
            TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l") };
        Pose.ParentIndices = { INDEX_NONE, 0, 1, 2, 3, 4, 1, 6, 7 };
        const FVector Elbow(30, 0, 0);
        const double Bend = FMath::DegreesToRadians(40.0);
        const FVector Hand = Elbow + FVector(FMath::Cos(Bend), FMath::Sin(Bend), 0) * 25;
        for (int32 Index = 0; Index < Frames.Num(); ++Index)
        {
            const FQuat Body = Frames[Index].Body;
            const FQuat Arm = Body * Frames[Index].ArmOnly;

            FJJReviewPoseSample Sample;
            Sample.SourceFrame = Index;
            Sample.TimeSeconds = static_cast<double>(Index) / Rate;
            const FTransform Bones[] =
            {
                FTransform::Identity, FTransform(Body), FTransform(Body),
                FTransform(Arm), FTransform(Arm, Arm.RotateVector(Elbow)), FTransform(Arm, Arm.RotateVector(Hand)),
                FTransform(Body), FTransform(Body, Body.RotateVector(Elbow)), FTransform(Body, Body.RotateVector(Hand))
            };
            for (const FTransform& Transform : Bones)
            {
                Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Transform));
            }
            Sample.RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
            Pose.Samples.Add(Sample);
        }
        Pose.DurationSeconds = Pose.Samples.Last().TimeSeconds;
        return Pose;
    }

    FJJReviewProfileSettings R16Only(const TCHAR* Check)
    {
        const FJJReviewProfileSettings Default;
        FJJReviewProfileSettings Result;
        Result.Checks.Reset();
        Result.Checks.Add(Check, Default.Checks.FindChecked(Check));
        return Result;
    }

    FString R16Rows(const TArray<FJJReviewCheckResult>& Rows)
    {
        TArray<FString> Lines;
        for (const FJJReviewCheckResult& Row : Rows)
        {
            Lines.Add(FString::Printf(TEXT("%s %s %.2f %d-%d %s"), *Row.Status, *Row.Bone.ToString(), Row.Measured, Row.StartFrame, Row.EndFrame, *Row.Message));
        }
        return FString::Join(Lines, TEXT("; "));
    }

    bool R16Flagged(const TArray<FJJReviewCheckResult>& Rows)
    {
        return Rows.ContainsByPredicate([](const FJJReviewCheckResult& Row)
        {
            return Row.Status == TEXT("failed") || Row.Status == TEXT("warning");
        });
    }

    FJJReviewDraft R16Draft(const TCHAR* Key, const TCHAR* Text, int32 Start = -1, int32 End = -1)
    {
        FJJReviewDraft Draft;
        Draft.Key = Key;
        Draft.Text = Text;
        Draft.BaseText = TEXT("원래 글");
        Draft.StartFrame = Start;
        Draft.EndFrame = End;
        return Draft;
    }
}

using namespace JJAnimReviewKitR16TestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR16CheckTest, "JJAnimReviewKit.R16.ArmStillTrunkFlipAndSkip", R16TestFlags)

bool FJJAnimReviewR16CheckTest::RunTest(const FString& Parameters)
{
    const FJJReviewProfileSettings Still = R16Only(TEXT("arm_still"));
    for (const int32 Rate : { 30, 60 })
    {
        // Exactly one 0.4 second window.
        const int32 Steps = Rate * 2 / 5;
        auto Run = [&](double BodyDegrees, double ArmDegrees)
        {
            TArray<FR16Frame> Frames;
            for (int32 Index = 0; Index <= Steps; ++Index)
            {
                FR16Frame& Frame = Frames.AddDefaulted_GetRef();
                Frame.Body = FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(BodyDegrees * Index / Steps));
                Frame.ArmOnly = FQuat(FVector::YAxisVector, FMath::DegreesToRadians(ArmDegrees * Index / Steps));
            }
            return JJAnimReviewChecks::Evaluate(R16Pose(Frames, Rate), Still, FJJReviewCheckContext());
        };
        const TArray<FJJReviewCheckResult> Over = Run(121, 0);
        TestTrue(FString::Printf(TEXT("%d fps, 121 degrees with a frozen arm: %s"), Rate, *R16Rows(Over)),
            Over.Num() == 1 && Over[0].Status == TEXT("warning") && Over[0].Bone == FName(TEXT("upperarm_l"))
            && FMath::IsNearlyEqual(Over[0].Measured, 121.0, 0.05) && Over[0].StartFrame == 0 && Over[0].EndFrame == Steps);
        const TArray<FJJReviewCheckResult> Under = Run(119, 0);
        TestFalse(FString::Printf(TEXT("%d fps, 119 degrees: %s"), Rate, *R16Rows(Under)), R16Flagged(Under));
        const TArray<FJJReviewCheckResult> Moving = Run(180, 30);
        TestFalse(FString::Printf(TEXT("%d fps, the arm moves: %s"), Rate, *R16Rows(Moving)), R16Flagged(Moving));
    }

    // limb_flip: a one-step turn of the whole body around the arm is not a flip, the same turn of the arm alone is.
    FJJReviewCheckContext Context;
    for (const bool bArm : { true, false })
    {
        FJJReviewLimb& Limb = Context.Limbs.AddDefaulted_GetRef();
        Limb.Upper = bArm ? TEXT("upperarm_l") : TEXT("thigh_l");
        Limb.Middle = bArm ? TEXT("lowerarm_l") : TEXT("calf_l");
        Limb.End = bArm ? TEXT("hand_l") : TEXT("foot_l");
        Limb.ReferenceBendDegrees = 20;
        Limb.Axis = FVector::ZAxisVector;
    }
    const double Bend = FMath::DegreesToRadians(40.0);
    const FVector Line = (FVector(30, 0, 0) + FVector(FMath::Cos(Bend), FMath::Sin(Bend), 0) * 25).GetSafeNormal();
    const FQuat Roll(Line, FMath::DegreesToRadians(60.0));
    TArray<FR16Frame> Whole;
    Whole.SetNum(4);
    TArray<FR16Frame> Alone = Whole;
    for (int32 Index = 2; Index < 4; ++Index)
    {
        Whole[Index].Body = Roll;
        Alone[Index].ArmOnly = Roll;
    }
    const FJJReviewProfileSettings Flip = R16Only(TEXT("limb_flip"));
    const TArray<FJJReviewCheckResult> Together = JJAnimReviewChecks::Evaluate(R16Pose(Whole, 30), Flip, Context);
    TestFalse(TEXT("Body and limbs turn together: ") + R16Rows(Together), R16Flagged(Together));
    const TArray<FJJReviewCheckResult> NoTrunk = JJAnimReviewChecks::Evaluate(R16Pose(Whole, 30, false), Flip, Context);
    TestTrue(TEXT("Without trunk bones the component space is used: ") + R16Rows(NoTrunk), R16Flagged(NoTrunk));
    const TArray<FJJReviewCheckResult> Real = JJAnimReviewChecks::Evaluate(R16Pose(Alone, 30), Flip, Context);
    TestTrue(TEXT("The arm alone still flips: ") + R16Rows(Real), R16Flagged(Real) && Real[0].Bone == FName(TEXT("lowerarm_l")));

    // -Skip separator.
    const FString Output = TEXT("ClaudeTests_R16_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString Root;
    FString Error;
    if (!TestTrue(TEXT("Output root"), FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error)))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Root, false, true);
    };
    auto Skip = [&](const TCHAR* Value)
    {
        FJJAnimReviewRequest Request;
        Request.Asset = R16Idle;
        Request.Output = Output;
        Request.Skip = FString(Value);
        return JJAnimReviewService::Run(Request);
    };
    const FJJAnimReviewResponse Plain = Skip(TEXT("pop:사격 반동, 의도됨"));
    TestTrue(TEXT("A comma in a reason is accepted: ") + Plain.Error, Plain.ExitCode != 2);
    for (const TCHAR* Value : { TEXT("pop:a, joint_range:b"), TEXT("pop:a,Joint_Range :b"), TEXT("pop:a, PARTNER_DISTANCE:b") })
    {
        const FJJAnimReviewResponse Refused = Skip(Value);
        TestTrue(FString::Printf(TEXT("%s is refused: %s"), Value, *Refused.Error), Refused.ExitCode == 2 && Refused.Error.Contains(TEXT("';'")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR16DraftTest, "JJAnimReviewKit.R16.DraftFile", R16TestFlags)

bool FJJAnimReviewR16DraftTest::RunTest(const FString& Parameters)
{
    // A unique asset path that does not exist, so no real review folder can be touched.
    const FString Name = TEXT("ClaudeR16_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Asset = TEXT("/Game/ClaudeTests/") + Name + TEXT(".") + Name;
    FString Root;
    FString Error;
    if (!TestTrue(TEXT("Output root"), FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error)))
    {
        return false;
    }
    const FString Directory = Root / JJAnimReviewModel::AssetDirectoryKey(Asset);
    if (!TestFalse(TEXT("The test folder is new"), IFileManager::Get().DirectoryExists(*Directory)))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Directory, false, true);
    };
    const FString Path = Directory / TEXT("draft.json");
    auto Read = [&]()
    {
        FJJReviewDrafts Drafts;
        Error.Reset();
        TestTrue(TEXT("Drafts read: ") + Error, JJAnimReviewService::ReadDrafts(Asset, Drafts, Error));
        return Drafts;
    };
    auto Save = [&](const FJJReviewDraft& Draft)
    {
        Error.Reset();
        const bool bSaved = JJAnimReviewService::SaveDraft(Asset, Draft, Error);
        TestTrue(TEXT("Draft saves: ") + Error, bSaved);
    };

    TestTrue(TEXT("No folder reads as empty"), Read().Drafts.IsEmpty() && !IFileManager::Get().DirectoryExists(*Directory));
    Save(R16Draft(TEXT(""), TEXT("새 주석\n둘째 줄"), 3, 9));
    Save(R16Draft(TEXT("brief"), TEXT("방향")));
    FJJReviewDrafts Drafts = Read();
    TestTrue(TEXT("Both come back"), Drafts.Asset == Asset && Drafts.Drafts.Num() == 2 && Drafts.Drafts[0].Key.IsEmpty()
        && Drafts.Drafts[0].Text == TEXT("새 주석\n둘째 줄") && Drafts.Drafts[0].BaseText == TEXT("원래 글")
        && Drafts.Drafts[0].StartFrame == 3 && Drafts.Drafts[0].EndFrame == 9
        && Drafts.Drafts[1].Key == TEXT("brief") && Drafts.Drafts[1].StartFrame == -1);

    Save(R16Draft(TEXT("brief"), TEXT("고친 방향")));
    Drafts = Read();
    TestTrue(TEXT("Only that key changes"), Drafts.Drafts.Num() == 2 && Drafts.Drafts[0].Text == TEXT("새 주석\n둘째 줄")
        && Drafts.Drafts[0].StartFrame == 3 && Drafts.Drafts[1].Text == TEXT("고친 방향"));

    Save(R16Draft(TEXT(""), TEXT("")));
    Drafts = Read();
    TestTrue(TEXT("Empty text removes the key"), Drafts.Drafts.Num() == 1 && Drafts.Drafts[0].Key == TEXT("brief"));
    Save(R16Draft(TEXT("brief"), TEXT("")));
    TestFalse(TEXT("The last removal deletes the file"), IFileManager::Get().FileExists(*Path));

    FFileHelper::SaveStringToFile(TEXT("{broken"), *Path);
    Error.Reset();
    Drafts = FJJReviewDrafts();
    TestTrue(TEXT("A broken file reads as empty with a notice"), JJAnimReviewService::ReadDrafts(Asset, Drafts, Error) && Drafts.Drafts.IsEmpty() && !Error.IsEmpty());
    FString Kept;
    FFileHelper::LoadFileToString(Kept, *(Path + TEXT(".broken")));
    TestTrue(TEXT("The broken content is kept aside"), Kept == TEXT("{broken") && !IFileManager::Get().FileExists(*Path));
    Save(R16Draft(TEXT("note"), TEXT("계속")));
    TestTrue(TEXT("Work continues"), Read().Drafts.Num() == 1);
    return true;
}

#endif
