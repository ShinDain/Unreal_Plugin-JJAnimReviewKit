#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "HAL/FileManager.h"
#include "JJAnimReviewChecks.h"
#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewMontage.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace JJAnimReviewKitR11TestsPrivate
{
    constexpr EAutomationTestFlags R11TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R11Idle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");
    const FString R11Walk = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");

    struct FR11Arm
    {
        // Bend of the elbow, turn of the lower bone about the arm (moves the bend normal away from the hinge), and a turn of the whole arm.
        double Bend = 40;
        double Off = 0;
        FQuat Whole = FQuat::Identity;
        // Turn around the shoulder-hand line.
        double Roll = 0;
    };

    // root, upperarm_l, lowerarm_l, hand_l. Bent in XY, so the bend normal is +Z in component space.
    FJJReviewPoseData R11Pose(const TArray<FR11Arm>& Frames, int32 Rate = 30, double LastInterval = 1)
    {
        FJJReviewPoseData Pose;
        Pose.RateNumerator = Rate;
        Pose.RateDenominator = 1;
        Pose.BoneNames = { TEXT("root"), TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l") };
        Pose.ParentIndices = { INDEX_NONE, 0, 1, 2 };
        for (int32 Index = 0; Index < Frames.Num(); ++Index)
        {
            const FR11Arm& Arm = Frames[Index];
            const FVector Elbow(30, 0, 0);
            const double Angle = FMath::DegreesToRadians(Arm.Bend);
            const FVector Hand = Elbow + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0) * 25;
            const FQuat Lower(FVector::XAxisVector, FMath::DegreesToRadians(Arm.Off));
            const FQuat Turn = Arm.Whole * FQuat(Hand.GetSafeNormal(), FMath::DegreesToRadians(Arm.Roll));

            FJJReviewPoseSample Sample;
            Sample.SourceFrame = Index;
            Sample.TimeSeconds = Index == Frames.Num() - 1 && Index > 0 ? (Index - 1 + LastInterval) / Rate : static_cast<double>(Index) / Rate;
            for (const FTransform& Bone : { FTransform::Identity, FTransform(Turn), FTransform(Turn * Lower, Turn.RotateVector(Elbow)), FTransform(Turn, Turn.RotateVector(Hand)) })
            {
                Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Bone));
            }
            Sample.RootMotion = FJJReviewTransform::FromTransform(FTransform::Identity);
            Pose.Samples.Add(Sample);
        }
        Pose.DurationSeconds = Pose.Samples.Last().TimeSeconds;
        return Pose;
    }

    FJJReviewCheckContext R11Limb(double ReferenceBend, const FVector& Axis = FVector::ZAxisVector)
    {
        FJJReviewCheckContext Context;
        FJJReviewLimb& Limb = Context.Limbs.AddDefaulted_GetRef();
        Limb.Upper = TEXT("upperarm_l");
        Limb.Middle = TEXT("lowerarm_l");
        Limb.End = TEXT("hand_l");
        Limb.ReferenceBendDegrees = ReferenceBend;
        Limb.Axis = Axis;
        return Context;
    }

    FJJReviewProfileSettings R11Only(const TCHAR* Check)
    {
        const FJJReviewProfileSettings Default;
        FJJReviewProfileSettings Result;
        Result.Checks.Reset();
        Result.Checks.Add(Check, Default.Checks.FindChecked(Check));
        return Result;
    }

    // "failed 61.0@0; ..." or the single passed/skipped row.
    FString R11Rows(const TArray<FJJReviewCheckResult>& Rows)
    {
        TArray<FString> Lines;
        for (const FJJReviewCheckResult& Row : Rows)
        {
            Lines.Add(FString::Printf(TEXT("%s %s %.1f@%d %s"), *Row.Status, *Row.Bone.ToString(), Row.Measured, Row.EndFrame, *Row.Message));
        }
        return FString::Join(Lines, TEXT("; "));
    }

    FString R11Worst(const TArray<FJJReviewCheckResult>& Rows)
    {
        if (Rows.IsEmpty())
        {
            return TEXT("none");
        }
        double Worst = 0;
        for (const FJJReviewCheckResult& Row : Rows)
        {
            Worst = FMath::Max(Worst, Row.Measured);
        }
        return FString::Printf(TEXT("%s %.0f"), *Rows[0].Status, Worst);
    }

    FJJReviewMontageSegment R11Segment(double Start, double End, int32 Loops = 1)
    {
        FJJReviewMontageSegment Segment;
        Segment.Start = Start;
        Segment.End = End;
        Segment.Loops = Loops;
        return Segment;
    }

    // "0>1 1.00>1.00 ref gap"
    FString R11Boundaries(const TArray<FJJReviewMontageSegment>& Segments, const TArray<FJJReviewMontageSection>& Sections)
    {
        FJJReviewMontageTrack Track;
        Track.Segments = Segments;
        TArray<FString> Lines;
        for (const FJJReviewMontageBoundary& Boundary : JJAnimReviewMontage::Boundaries(Track, Sections))
        {
            Lines.Add(FString::Printf(TEXT("%d>%d %.2f>%.2f%s%s"), Boundary.Before, Boundary.After, Boundary.BeforeTime, Boundary.AfterTime,
                Boundary.bReference ? TEXT(" ref") : TEXT(""), Boundary.bGap ? TEXT(" gap") : TEXT("")));
        }
        return FString::Join(Lines, TEXT(" | "));
    }

    int32 R11Count(const FString& Text, const FString& Part)
    {
        int32 Count = 0;
        for (int32 At = Text.Find(Part); At != INDEX_NONE; At = Text.Find(Part, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Part.Len()))
        {
            ++Count;
        }
        return Count;
    }
}

using namespace JJAnimReviewKitR11TestsPrivate;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR11LimbTest, "JJAnimReviewKit.R11.Limbs", R11TestFlags)

bool FJJAnimReviewR11LimbTest::RunTest(const FString& Parameters)
{
    const FJJReviewProfileSettings Direction = R11Only(TEXT("limb_direction"));
    const FJJReviewProfileSettings Flip = R11Only(TEXT("limb_flip"));
    auto Dir = [&](double Bend, double Off, const FJJReviewCheckContext& Context)
    {
        FR11Arm Arm;
        Arm.Bend = Bend;
        Arm.Off = Off;
        return R11Worst(JJAnimReviewChecks::Evaluate(R11Pose({ Arm, Arm }), Direction, Context));
    };
    const FJJReviewCheckContext Strong = R11Limb(20);
    TestEqual(TEXT("Bent, inside the limit"), Dir(40, 59, Strong), FString(TEXT("passed 0")));
    TestEqual(TEXT("Bent, over the limit"), Dir(40, 61, Strong), FString(TEXT("failed 61")));
    TestEqual(TEXT("Less bent: 60 is not enough"), Dir(30, 90, Strong), FString(TEXT("passed 0")));
    TestEqual(TEXT("Less bent: backwards"), Dir(30, 130, Strong), FString(TEXT("failed 130")));
    TestEqual(TEXT("Almost straight is never judged"), Dir(9, 180, Strong), FString(TEXT("passed 0")));

    // The sign of a nearly straight reference is taken from the clip, a clear one is trusted.
    TestEqual(TEXT("Weak reference the other way round"), Dir(40, 5, R11Limb(5, -FVector::ZAxisVector)), FString(TEXT("passed 0")));
    TestEqual(TEXT("Strong reference the other way round"), Dir(40, 5, R11Limb(20, -FVector::ZAxisVector)), FString(TEXT("failed 175")));
    TestEqual(TEXT("Weak reference without a bent frame"), Dir(8, 5, R11Limb(5)), FString(TEXT("skipped 0")));
    TestEqual(TEXT("Straight reference"), Dir(40, 170, R11Limb(1)), FString(TEXT("skipped 0")));
    const TArray<FJJReviewCheckResult> NoLimb = JJAnimReviewChecks::Evaluate(R11Pose({ FR11Arm(), FR11Arm() }), Direction, FJJReviewCheckContext());
    TestTrue(TEXT("Other skeletons are skipped, not warned: ") + R11Rows(NoLimb), NoLimb.Num() == 1 && NoLimb[0].Status == TEXT("skipped") && NoLimb[0].Message == TEXT("팔다리 본 이름을 찾지 못함"));
    FJJReviewProfileSettings Ignored = Direction;
    Ignored.IgnoredBones = { TEXT("LowerArm_*") };
    FR11Arm Bad;
    Bad.Off = 100;
    TestTrue(TEXT("Ignored middle bone"), !R11Rows(JJAnimReviewChecks::Evaluate(R11Pose({ Bad, Bad }), Ignored, Strong)).Contains(TEXT("failed")));

    auto Turn = [&](double Degrees, const FVector& Axis, double Roll, double Bend, int32 Rate, double LastInterval)
    {
        TArray<FR11Arm> Frames;
        for (int32 Index = 0; Index < 4; ++Index)
        {
            FR11Arm& Arm = Frames.AddDefaulted_GetRef();
            Arm.Bend = Bend;
            Arm.Whole = FQuat(Axis.GetSafeNormal(), FMath::DegreesToRadians(Degrees * Index));
            // One step between samples 1 and 2; a steady rotation is not a flip since R13.
            Arm.Roll = Index >= 2 ? Roll : 0;
        }
        return JJAnimReviewChecks::Evaluate(R11Pose(Frames, Rate, LastInterval), Flip, Strong);
    };
    TestEqual(TEXT("A fast swing of the whole arm is not a flip"), R11Worst(Turn(50, FVector::ZAxisVector, 0, 40, 30, 1)), FString(TEXT("passed 0")));
    TestEqual(TEXT("50 degrees about the arm"), R11Worst(Turn(0, FVector::ZAxisVector, 50, 40, 30, 1)), FString(TEXT("failed 50")));
    TestEqual(TEXT("30 degrees about the arm warns"), R11Worst(Turn(0, FVector::ZAxisVector, 30, 40, 30, 1)), FString(TEXT("warning 30")));
    TestEqual(TEXT("19 degrees about the arm"), R11Worst(Turn(0, FVector::ZAxisVector, 19, 40, 30, 1)), FString(TEXT("passed 0")));
    TestEqual(TEXT("25 degrees at 60 fps count as 50"), R11Worst(Turn(0, FVector::ZAxisVector, 25, 40, 60, 1)), FString(TEXT("failed 50")));
    TestEqual(TEXT("Not bent enough"), R11Worst(Turn(0, FVector::ZAxisVector, 90, 19, 30, 1)), FString(TEXT("passed 0")));
    const TArray<FJJReviewCheckResult> Short = Turn(0, FVector::ZAxisVector, 50, 40, 30, 0.3);
    TestTrue(TEXT("A short last step is left out: ") + R11Rows(Short), !Short.IsEmpty() && FMath::IsNearlyEqual(Short.Last().Measured, 50, 0.1) && Short.Last().EndFrame == 2);
    TestTrue(TEXT("Reported on the elbow at the later frame: ") + R11Rows(Short), !Short.IsEmpty() && Short[0].Bone == FName(TEXT("lowerarm_l")) && Short[0].StartFrame == 1 && Short[0].Unit == TEXT("deg"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR11OverlapTest, "JJAnimReviewKit.R11.Overlap", R11TestFlags)

bool FJJAnimReviewR11OverlapTest::RunTest(const FString& Parameters)
{
    FJJReviewBodyShape Tube;
    Tube.Start = FVector(-10, 0, 0);
    Tube.End = FVector(10, 0, 0);
    Tube.Radius = 4;
    FJJReviewBodyShape Ball;
    Ball.Radius = 3;
    TestEqual(TEXT("Beside the tube"), JJAnimReviewChecks::OverlapDepth(Tube, FTransform::Identity, Ball, FTransform(FVector(5, 6, 0))), 1.0, 1.e-6);
    TestEqual(TEXT("Past its end"), JJAnimReviewChecks::OverlapDepth(Tube, FTransform::Identity, Ball, FTransform(FVector(20, 0, 0))), -3.0, 1.e-6);
    TestEqual(TEXT("Bone scale"), JJAnimReviewChecks::OverlapDepth(Tube, FTransform(FQuat::Identity, FVector::ZeroVector, FVector(2)), Ball, FTransform(FVector(20, 10, 0))), 1.0, 1.e-6);

    // The hand sits at (cos, sin) of the bend; the other shapes are placed on the root around it.
    FR11Arm Arm;
    Arm.Bend = 90;
    const FJJReviewPoseData Pose = R11Pose({ Arm, Arm });
    FJJReviewCheckContext Context;
    auto Pair = [&](const TCHAR* First, const TCHAR* Second, double Offset, double Reference)
    {
        FJJReviewBodyPair& Item = Context.BodyPairs.AddDefaulted_GetRef();
        Item.FirstBone = First;
        Item.SecondBone = Second;
        FJJReviewBodyShapePair& Shapes = Item.Shapes.AddDefaulted_GetRef();
        Shapes.First = Ball;
        Shapes.Second = Ball;
        Shapes.Second.Start = Shapes.Second.End = FVector(30 + Offset, 25, 0);
        Shapes.ReferenceOverlap = Reference;
    };
    const FJJReviewProfileSettings Overlap = R11Only(TEXT("body_overlap"));
    Pair(TEXT("hand_l"), TEXT("root"), 2, 0);
    TArray<FJJReviewCheckResult> Rows = JJAnimReviewChecks::Evaluate(Pose, Overlap, Context);
    TestTrue(TEXT("4 cm deep is told as a warning with the other bone: ") + R11Rows(Rows), !Rows.IsEmpty() && Rows[0].Status == TEXT("warning") && Rows[0].Bone == FName(TEXT("hand_l"))
        && Rows[0].Message == TEXT("with=root") && FMath::IsNearlyEqual(Rows[0].Measured, 4, 1.e-3));
    Context.BodyPairs[0].Shapes[0].ReferenceOverlap = 1.5;
    TestEqual(TEXT("What already touched in the reference pose is taken off"), R11Worst(JJAnimReviewChecks::Evaluate(Pose, Overlap, Context)), FString(TEXT("passed 0")));
    // Two shapes: the deeper one after the subtraction counts.
    FJJReviewBodyShapePair Second = Context.BodyPairs[0].Shapes[0];
    Second.ReferenceOverlap = 0.5;
    Context.BodyPairs[0].Shapes.Add(Second);
    Rows = JJAnimReviewChecks::Evaluate(Pose, Overlap, Context);
    TestTrue(TEXT("The deepest shape pair counts: ") + R11Rows(Rows), !Rows.IsEmpty() && FMath::IsNearlyEqual(Rows[0].Measured, 3.5, 1.e-3));

    Pair(TEXT("hand_l"), TEXT("upperarm_l"), 0, 0);
    Rows = JJAnimReviewChecks::Evaluate(Pose, Overlap, Context);
    const TArray<FJJReviewFinding> Findings = JJAnimReviewFindings::Group(Rows);
    TestTrue(FString::Printf(TEXT("One finding for each touched bone (%d): %s"), Findings.Num(), *R11Rows(Rows)), Findings.Num() == 2 && Findings[0].Axis != Findings[1].Axis
        && Findings.ContainsByPredicate([](const FJJReviewFinding& Item) { return Item.Axis == TEXT("with=root"); }));
    for (const TCHAR* Name : { TEXT("hand_*"), TEXT("root") })
    {
        FJJReviewProfileSettings Ignored = Overlap;
        Ignored.IgnoredBones = { Name };
        TestTrue(FString::Printf(TEXT("Ignoring %s"), Name), !R11Rows(JJAnimReviewChecks::Evaluate(Pose, Ignored, Context)).Contains(TEXT("with=root")));
    }
    TestEqual(TEXT("No shapes"), R11Worst(JJAnimReviewChecks::Evaluate(Pose, Overlap, FJJReviewCheckContext())), FString(TEXT("skipped 0")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR11OrderTest, "JJAnimReviewKit.R11.OrderAndDefaults", R11TestFlags)

bool FJJAnimReviewR11OrderTest::RunTest(const FString& Parameters)
{
    const FJJReviewProfileSettings Default;
    TestEqual(TEXT("Fourteen checks"), Default.Checks.Num(), 14);
    TestTrue(TEXT("Levels"), Default.Checks[TEXT("limb_direction")].Severity == TEXT("failed") && Default.Checks[TEXT("limb_flip")].Severity == TEXT("failed")
        && Default.Checks[TEXT("body_overlap")].Severity == TEXT("warning"));

    FJJReviewBundle Bundle;
    Bundle.Asset = TEXT("/Game/ClaudeTest/Fake.Fake");
    Bundle.TakeNumber = 1;
    Bundle.Take = TEXT("take_1");
    Bundle.CheckStatus = TEXT("failed");
    int32 Frame = 0;
    auto Row = [&](const TCHAR* Check, const TCHAR* Status, const FString& Bone, double Measured, double Limit, const TCHAR* Message = TEXT(""))
    {
        FJJReviewCheckResult& Item = Bundle.Checks.AddDefaulted_GetRef();
        Item.Check = Check;
        Item.Status = Status;
        Item.Bone = FName(*Bone);
        Item.StartFrame = Item.EndFrame = Frame++;
        Item.Measured = Measured;
        Item.Threshold = Limit;
        Item.Unit = TEXT("deg");
        Item.Message = Message;
    };
    for (int32 Index = 0; Index < 30; ++Index)
    {
        Row(TEXT("pop"), TEXT("failed"), FString::Printf(TEXT("finger_%d"), Index), 400 + Index, 45);
    }
    Row(TEXT("joint_limits"), TEXT("warning"), TEXT("spine_01"), 80, 5);
    Row(TEXT("body_overlap"), TEXT("warning"), TEXT("hand_l"), 4, 3, TEXT("with=thigh_l"));
    Row(TEXT("limb_flip"), TEXT("failed"), TEXT("lowerarm_l"), 25, 24);
    Row(TEXT("limb_direction"), TEXT("failed"), TEXT("lowerarm_r"), 90, 60);
    Row(TEXT("box_contact"), TEXT("failed"), TEXT("hand_r"), 2, 1.9, TEXT("target=box"));
    Bundle.Findings = JJAnimReviewFindings::Group(Bundle.Checks);
    const FString Markdown = JJAnimReviewModel::MakeMarkdown(Bundle);
    const int32 Box = Markdown.Find(TEXT("box_contact"));
    const int32 Direction = Markdown.Find(TEXT("limb_direction"));
    const int32 Flip = Markdown.Find(TEXT("limb_flip"));
    const int32 Pop = Markdown.Find(TEXT("pop finger"));
    TestTrue(TEXT("Placed targets, then the new checks by ratio, then the rest:\n") + Markdown, Box != INDEX_NONE && Box < Direction && Direction < Flip && Flip < Pop);

    Bundle.Checks.RemoveAll([](const FJJReviewCheckResult& Item) { return Item.Check == TEXT("pop"); });
    Bundle.Findings = JJAnimReviewFindings::Group(Bundle.Checks);
    const FString Few = JJAnimReviewModel::MakeMarkdown(Bundle);
    TestTrue(TEXT("Failures, then the new warning, then the old warning:\n") + Few, Few.Find(TEXT("limb_flip")) < Few.Find(TEXT("body_overlap")) && Few.Find(TEXT("body_overlap")) < Few.Find(TEXT("joint_limits"))
        && Few.Contains(TEXT("with=thigh_l")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR11BoundaryTest, "JJAnimReviewKit.R11.MontageBoundaries", R11TestFlags)

bool FJJAnimReviewR11BoundaryTest::RunTest(const FString& Parameters)
{
    const TArray<FJJReviewMontageSegment> Two = { R11Segment(0, 1), R11Segment(1, 2) };
    const FName A(TEXT("A"));
    const FName B(TEXT("B"));
    const FName C(TEXT("C"));
    TestEqual(TEXT("Neighbours in one section"), R11Boundaries(Two, { { A, NAME_None, 0, 2 } }), FString(TEXT("0>1 1.00>1.00")));
    TestEqual(TEXT("Linked sections count once"), R11Boundaries(Two, { { A, B, 0, 1 }, { B, NAME_None, 1, 2 } }), FString(TEXT("0>1 1.00>1.00")));
    TestEqual(TEXT("Unlinked section is for reference"), R11Boundaries(Two, { { A, NAME_None, 0, 1 }, { B, NAME_None, 1, 2 } }), FString(TEXT("0>1 1.00>1.00 ref")));
    TestEqual(TEXT("A section inside one clip"), R11Boundaries({ R11Segment(0, 2) }, { { A, B, 0, 1 }, { B, NAME_None, 1, 2 } }), FString());
    TestEqual(TEXT("A section repeating itself"), R11Boundaries({ R11Segment(0, 2) }, { { A, B, 0, 1 }, { B, B, 1, 2 } }), FString(TEXT("0>0 2.00>1.00")));
    TestEqual(TEXT("Start, loop, unlinked end"), R11Boundaries({ R11Segment(0, 1), R11Segment(1, 2), R11Segment(2, 3) }, { { A, B, 0, 1 }, { B, B, 1, 2 }, { C, NAME_None, 2, 3 } }),
        FString(TEXT("0>1 1.00>1.00 | 1>2 2.00>2.00 ref | 1>1 2.00>1.00")));
    TestEqual(TEXT("Jump over a section"), R11Boundaries({ R11Segment(0, 1), R11Segment(1, 2), R11Segment(2, 3) }, { { A, C, 0, 1 }, { B, C, 1, 2 }, { C, NAME_None, 2, 3 } }),
        FString(TEXT("0>1 1.00>1.00 ref | 0>2 1.00>2.00 | 1>2 2.00>2.00")));
    TestEqual(TEXT("A looping clip"), R11Boundaries({ R11Segment(0, 3, 3) }, { { A, NAME_None, 0, 3 } }), FString(TEXT("0>0 1.00>1.00")));
    TestEqual(TEXT("Gap"), R11Boundaries({ R11Segment(0, 1), R11Segment(1.1, 2) }, { { A, NAME_None, 0, 2 } }), FString(TEXT("0>1 1.00>1.10 gap")));
    TestEqual(TEXT("Tiny gap is compared"), R11Boundaries({ R11Segment(0, 1), R11Segment(1.018, 2) }, { { A, NAME_None, 0, 2 } }), FString(TEXT("0>1 1.00>1.02")));
    TestEqual(TEXT("Gap before a linked section counts once"), R11Boundaries({ R11Segment(0, 1), R11Segment(1.1, 2) }, { { A, B, 0, 1.1 }, { B, NAME_None, 1.1, 2 } }), FString(TEXT("0>1 1.00>1.10 gap")));
    TestEqual(TEXT("Gap before an unlinked section"), R11Boundaries({ R11Segment(0, 1), R11Segment(1.1, 2) }, { { A, NAME_None, 0, 1.1 }, { B, NAME_None, 1.1, 2 } }), FString(TEXT("0>1 1.00>1.10 ref gap")));

    // Turning elbow: 20 degrees of jump after the motion of either side is taken off.
    auto Clip = [](double First, double Step, const FVector& Offset)
    {
        TArray<FR11Arm> Frames;
        for (int32 Index = 0; Index < 4; ++Index)
        {
            Frames.AddDefaulted_GetRef().Off = First + Step * Index;
        }
        FJJReviewPoseData Pose = R11Pose(Frames);
        for (FJJReviewPoseSample& Sample : Pose.Samples)
        {
            for (FJJReviewTransform& Bone : Sample.ComponentTransforms)
            {
                FTransform Moved = Bone.ToTransform();
                Moved.AddToTranslation(Offset);
                Bone = FJJReviewTransform::FromTransform(Moved);
            }
        }
        return Pose;
    };
    const double Last = 3.0 / 30;
    const double Inner = 2.0 / 30;
    const double Next = 1.0 / 30;
    FJJReviewRootPolicy Free;
    FJJReviewRootPolicy Locked;
    Locked.Mode = EJJReviewRootLock::Zero;
    const FJJReviewPoseData From = Clip(0, 10, FVector::ZeroVector);
    FJJReviewMontageJump Jump = JJAnimReviewMontage::Compare(From, Last, Inner, Free, Clip(60, 2, FVector(12, 0, 0)), 0, Next, Free, {});
    TestTrue(FString::Printf(TEXT("30 of difference less 10 of motion: %s %.2f, %s %.2f"), *Jump.RotationBone.ToString(), Jump.Rotation, *Jump.PositionBone.ToString(), Jump.Position),
        Jump.bCompared && Jump.RotationBone == FName(TEXT("lowerarm_l")) && FMath::IsNearlyEqual(Jump.Rotation, 20, 0.05) && FMath::IsNearlyEqual(Jump.Position, 12, 1.e-3));
    Jump = JJAnimReviewMontage::Compare(From, Last, Inner, Locked, Clip(60, 2, FVector(12, 0, 0)), 0, Next, Locked, { TEXT("lowerarm_*") });
    TestTrue(FString::Printf(TEXT("Locked root and an ignored elbow: %.2f, %.2f %s"), Jump.Rotation, Jump.Position, *Jump.RotationBone.ToString()), Jump.Position < 0.01 && Jump.RotationBone != FName(TEXT("lowerarm_l")));

    FJJReviewMontageReport Report;
    Report.Name = TEXT("AM_Fake");
    Report.Asset = TEXT("/Game/ClaudeTest/AM_Fake.AM_Fake");
    for (int32 Index = 0; Index < 200; ++Index)
    {
        Report.Failures.Add(FString::Printf(TEXT("DefaultSlot %d.00초 클립 → 클립: 회전 lowerarm_l 46.0deg"), Index));
    }
    Report.Notifies.Add(TEXT("0.10초 Apply: AS 3f"));
    const FString Markdown = JJAnimReviewMontage::Markdown(Report);
    const int32 Shown = R11Count(Markdown, TEXT("lowerarm_l"));
    TestTrue(FString::Printf(TEXT("%d bytes, %d rows"), FTCHARToUTF8(*Markdown).Length(), Shown), FTCHARToUTF8(*Markdown).Length() <= 6000 && Shown > 20
        && Markdown.Contains(FString::Printf(TEXT("%d줄 생략"), 201 - Shown)) && Markdown.TrimEnd().EndsWith(TEXT("따로 실행한다.")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR11MontageRunTest, "JJAnimReviewKit.R11.MontageRun", R11TestFlags)

bool FJJAnimReviewR11MontageRunTest::RunTest(const FString& Parameters)
{
    FString Error;
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R11Idle, Error));
    const TStrongObjectPtr<UAnimSequence> Walk(JJAnimReviewEngineCompat::LoadAnimation(R11Walk, Error));
    if (!TestTrue(TEXT("Clips load"), Idle.IsValid() && Walk.IsValid()))
    {
        return false;
    }

    // Lives in memory only; never saved.
    const FString Name = TEXT("AM_R11_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Package = CreatePackage(*(TEXT("/Game/ClaudeTests/") + Name));
    const TStrongObjectPtr<UAnimMontage> Montage(NewObject<UAnimMontage>(Package, *Name, RF_Public | RF_Standalone | RF_Transient));
    Montage->SetSkeleton(Idle->GetSkeleton());
    ON_SCOPE_EXIT
    {
        Montage->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
    };
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString Root;
    FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Root, false, true);
    };
    const FString File = Root / JJAnimReviewModel::AssetDirectoryKey(Montage->GetPathName()) / TEXT("montage.md");

    FJJAnimReviewRequest Request;
    Request.Asset = Montage->GetPathName();
    Request.Output = Output;
    FJJAnimReviewResponse Response;
    auto Build = [&](const TArray<UAnimSequence*>& Clips, double Gap = 0)
    {
        Montage->SlotAnimTracks.Reset();
        Montage->CompositeSections.Reset();
        FSlotAnimationTrack& Slot = Montage->AddSlot(TEXT("DefaultSlot"));
        float At = 0;
        for (UAnimSequence* Clip : Clips)
        {
            FAnimSegment& Segment = Slot.AnimTrack.AnimSegments.AddDefaulted_GetRef();
            Segment.SetAnimReference(Clip, true);
            Segment.StartPos = At;
            At = Segment.GetEndPos() + Gap;
        }
        Montage->SetCompositeLength(At - Gap);
        Montage->AddAnimCompositeSection(TEXT("Default"), 0);
    };
    auto Run = [&]()
    {
        // Segments are edited after Build in some cases, so the length follows them.
        Montage->SetCompositeLength(Montage->SlotAnimTracks[0].AnimTrack.GetLength());
        Response = JJAnimReviewService::Run(Request);
        FString Text;
        FFileHelper::LoadFileToString(Text, *File);
        return Text.Replace(TEXT("\r\n"), TEXT("\n"));
    };

    Build({ Idle.Get(), Walk.Get() });
    FString Text = Run();
    TestTrue(TEXT("Idle into walk jumps: ") + Response.Error + TEXT("\n") + Text, Response.ExitCode == 1 && Text.Contains(TEXT("결과: 실패 1 · 통과 0 · 참고 0 · 비교 안 함 0")) && Text.Contains(TEXT("deg")));
    TestTrue(TEXT("The answer names the asset folder: ") + Response.TakeDirectory, FPaths::IsSamePath(Response.TakeDirectory / TEXT("montage.md"), File));
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *FPaths::GetPath(File), TEXT("*"), true, true);
    TestFalse(TEXT("No take, no JSON, no leftover: ") + FString::Join(Files, TEXT(", ")), Files.ContainsByPredicate([](const FString& Item) { return Item.Contains(TEXT("take_")) || Item.EndsWith(TEXT(".json")) || Item.EndsWith(TEXT(".next")); }));

    // One clip cut in two plays on without a jump, also backwards.
    for (const float Rate : { 1.f, -1.f, 2.f })
    {
        Build({ Walk.Get(), Walk.Get() });
        TArray<FAnimSegment>& Segments = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments;
        const float Length = Walk->GetPlayLength();
        for (FAnimSegment& Segment : Segments)
        {
            Segment.AnimPlayRate = Rate;
        }
        Segments[Rate > 0 ? 0 : 1].AnimEndTime = Length * 0.4f;
        Segments[Rate > 0 ? 1 : 0].AnimStartTime = Length * 0.4f;
        Segments[1].StartPos = Segments[0].GetEndPos();
        Text = Run();
        TestTrue(FString::Printf(TEXT("A cut clip at rate %.0f: %s\n%s"), Rate, *Response.Error, *Text), Response.ExitCode == 0 && Text.Contains(TEXT("실패 0 · 통과 1")));
        Swap(Segments[0].AnimStartTime, Segments[1].AnimStartTime);
        Swap(Segments[0].AnimEndTime, Segments[1].AnimEndTime);
        Segments[1].StartPos = Segments[0].GetEndPos();
        Text = Run();
        AddInfo(FString::Printf(TEXT("R11 swapped halves at rate %.0f: exit %d\n%s"), Rate, Response.ExitCode, *Text));
    }

    // Three rounds of a part of the walk: the seam goes from the last pose of the part to its first.
    for (const float Rate : { 1.f, -1.f })
    {
        Build({ Walk.Get() });
        FAnimSegment& Segment = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0];
        Segment.AnimEndTime = Walk->GetPlayLength() * 0.25f;
        Segment.LoopingCount = 3;
        Segment.AnimPlayRate = Rate;
        Text = Run();
        const int32 Half = FMath::RoundToInt(Segment.AnimEndTime * Walk->GetSamplingFrameRate().AsDecimal());
        const FString Seam = Rate > 0 ? FString::Printf(TEXT("%s %df → %s 0f"), *Walk->GetName(), Half, *Walk->GetName()) : FString::Printf(TEXT("%s 0f → %s %df"), *Walk->GetName(), *Walk->GetName(), Half);
        TestTrue(FString::Printf(TEXT("Part of a walk repeated at rate %.0f, seam %s:\n%s"), Rate, *Seam, *Text), Response.ExitCode == 1 && Text.Contains(TEXT("실패 1 · 통과 0")) && Text.Contains(Seam));
    }

    // Unlinked section, notifies, a gap.
    Build({ Idle.Get(), Walk.Get() });
    const float Cut = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[1].StartPos;
    Montage->AddAnimCompositeSection(TEXT("Second"), Cut);
    for (FCompositeSection& Section : Montage->CompositeSections)
    {
        Section.NextSectionName = NAME_None;
    }
    FAnimNotifyEvent& Notify = Montage->Notifies.AddDefaulted_GetRef();
    Notify.NotifyName = TEXT("Apply");
    Notify.Link(Montage.Get(), Cut + 0.1f);
    Text = Run();
    const int32 Contact = FMath::RoundToInt(0.1 * Walk->GetSamplingFrameRate().AsDecimal());
    TestTrue(TEXT("Unlinked sections do not fail:\n") + Text, Response.ExitCode == 0 && Text.Contains(TEXT("실패 0 · 통과 0 · 참고 1")));
    TestTrue(TEXT("The notify names the clip and its frame"), Text.Contains(FString::Printf(TEXT("Apply: %s %df"), *Walk->GetName(), Contact)));
    Montage->Notifies.Reset();
    for (FCompositeSection& Section : Montage->CompositeSections)
    {
        Section.NextSectionName = Section.SectionName == FName(TEXT("Second")) ? FName(NAME_None) : FName(TEXT("Second"));
    }
    Text = Run();
    TestTrue(TEXT("Linked, the same place fails once:\n") + Text, Response.ExitCode == 1 && Text.Contains(TEXT("실패 1 · 통과 0 · 참고 0")));
    Build({ Idle.Get(), Idle.Get() }, 0.1);
    Text = Run();
    TestTrue(TEXT("A gap fails:\n") + Text, Response.ExitCode == 1 && Text.Contains(TEXT("빈 구간 0.100초")));

    // An additive clip or an empty segment is told, not compared.
    const TEnumAsByte<EAdditiveAnimationType> Additive = Walk->AdditiveAnimType;
    Walk->AdditiveAnimType = AAT_LocalSpaceBase;
    Build({ Idle.Get(), Walk.Get() });
    Text = Run();
    Walk->AdditiveAnimType = Additive;
    TestTrue(TEXT("Additive clip:\n") + Text, Response.ExitCode == 0 && Text.Contains(TEXT("비교 안 함 1")) && Text.Contains(TEXT("가산")));

    // Arguments that need a clip.
    const FString Before = Run();
    for (int32 Case = 0; Case < 4; ++Case)
    {
        FJJAnimReviewRequest Refused = Request;
        if (Case == 0)
        {
            Refused.Sources = R11Idle;
        }
        else if (Case == 1)
        {
            Refused.Loop = TEXT("true");
        }
        else if (Case == 2)
        {
            Refused.Skip = TEXT("pop:reason");
        }
        else
        {
            Refused.bCapture = true;
        }
        const FJJAnimReviewResponse Answer = JJAnimReviewService::Run(Refused);
        TestTrue(FString::Printf(TEXT("Argument %d is refused with a reason: %s"), Case, *Answer.Error), Answer.ExitCode == 2 && Answer.Error.Contains(TEXT("AnimMontage")));
    }
    TestEqual(TEXT("The same montage gives the same file"), Run(), Before);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR11ContextTest, "JJAnimReviewKit.R11.SkeletonContext", R11TestFlags)

bool FJJAnimReviewR11ContextTest::RunTest(const FString& Parameters)
{
    // -JJR11Clips=<asset|asset...> also measures the stored takes of those clips (local data, read only).
    // A clip that no longer exists is measured with the skeleton of the clip before it.
    TStrongObjectPtr<UAnimSequence> LastLoaded;
    FString Clips = R11Idle + TEXT("|") + R11Walk;
    FString Extra;
    if (FParse::Value(FCommandLine::Get(), TEXT("-JJR11Clips="), Extra, false))
    {
        Clips += TEXT("|") + Extra;
    }
    TArray<FString> Assets;
    Clips.ParseIntoArray(Assets, TEXT("|"));
    for (const FString& Asset : Assets)
    {
        FString Error;
        TStrongObjectPtr<UAnimSequence> Animation(FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Asset)) ? JJAnimReviewEngineCompat::LoadAnimation(Asset, Error) : nullptr);
        if (!Animation.IsValid())
        {
            Animation = LastLoaded;
        }
        if (!TestTrue(TEXT("Clip loads: ") + Asset, Animation.IsValid()))
        {
            continue;
        }
        LastLoaded = Animation;
        FJJReviewProfileSettings Profile;
        bool bEstimated = false;
        JJAnimReviewEngineCompat::ResolveProfile(Animation.Get(), TEXT(""), Profile, bEstimated, Error);
        const FJJReviewCheckContext Context = JJAnimReviewEngineCompat::CheckContext(Animation.Get(), Profile);
        TSet<FString> Pairs;
        int32 Shapes = 0;
        for (const FJJReviewBodyPair& Pair : Context.BodyPairs)
        {
            TArray<FString> Names = { Pair.FirstBone.ToString(), Pair.SecondBone.ToString() };
            Names.Sort();
            const FString Key = FString::Join(Names, TEXT("+"));
            TestFalse(TEXT("Each pair of bones once: ") + Key, Pairs.Contains(Key));
            Pairs.Add(Key);
            Shapes += Pair.Shapes.Num();
        }
        TArray<FString> Limbs;
        for (const FJJReviewLimb& Limb : Context.Limbs)
        {
            Limbs.Add(FString::Printf(TEXT("%s %s %.1f"), *Limb.Middle.ToString(), *Limb.Axis.ToCompactString(), Limb.ReferenceBendDegrees));
        }
        AddInfo(FString::Printf(TEXT("R11CTX %s estimated=%d limbs[%s] pairs=%d shapes=%d"), *Animation->GetName(), bEstimated, *FString::Join(Limbs, TEXT(", ")), Pairs.Num(), Shapes));

        FString Root;
        FJJAnimReviewStore Store;
        TArray<FJJReviewBundle> Takes;
        FJJAnimReviewStore::ResolveOutputRoot(TEXT(""), Root, Error);
        if (!Store.OpenReadOnly(Root, Asset, Error) || !Store.ReadTakes(Takes, Error))
        {
            continue;
        }
        for (const FJJReviewBundle& Take : Takes)
        {
            FJJReviewPoseData Pose;
            if (!Store.ReadPose(Take, Pose, Error))
            {
                continue;
            }
            FJJReviewProfileSettings New = Profile;
            for (auto It = New.Checks.CreateIterator(); It; ++It)
            {
                if (It.Key() != FName(TEXT("limb_direction")) && It.Key() != FName(TEXT("limb_flip")) && It.Key() != FName(TEXT("body_overlap")) && It.Key() != FName(TEXT("arm_still")))
                {
                    It.RemoveCurrent();
                }
            }
            const double Began = FPlatformTime::Seconds();
            const TArray<FJJReviewCheckResult> Rows = JJAnimReviewChecks::Evaluate(Pose, New, Context);
            const double Spent = FPlatformTime::Seconds() - Began;
            for (const FJJReviewCheckResult& Row : Rows)
            {
                if (Row.Check == TEXT("arm_still"))
                {
                    AddInfo(FString::Printf(TEXT("R16ARM %s %s %s %s %d-%d %.2f %s"), *FPackageName::ObjectPathToObjectName(Asset), *Take.Take,
                        *Row.Status, *Row.Bone.ToString(), Row.StartFrame, Row.EndFrame, Row.Measured, *Row.Message));
                }
            }
            TArray<FString> Lines;
            for (const FJJReviewFinding& Finding : JJAnimReviewFindings::Group(Rows))
            {
                Lines.Add(FString::Printf(TEXT("%s %s %s %s %.1f@%d"), *Finding.Severity, *Finding.Check, *Finding.Bone.ToString(), *Finding.Axis, Finding.Measured, Finding.PeakStartFrame));
            }
            AddInfo(FString::Printf(TEXT("R11TAKE %s %s frames=%d %.3fs: %s"), *FPackageName::ObjectPathToObjectName(Asset), *Take.Take, Pose.Samples.Num(), Spent, *FString::Join(Lines, TEXT("; "))));
        }
    }
    return true;
}

#endif
