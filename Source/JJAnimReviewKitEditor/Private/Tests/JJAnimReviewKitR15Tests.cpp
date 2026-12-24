#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "JJAnimReviewBodySpeed.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewKitRomTestPose.h"
#include "UObject/StrongObjectPtr.h"

namespace JJAnimReviewKitR15TestsPrivate
{
    using namespace JJAnimReviewKitRomTestPose;

    constexpr EAutomationTestFlags R15TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const TCHAR* R15Standards[] = { TEXT("female"), TEXT("male"), TEXT("machine") };

    // Frames of a motion described as a function of time.
    FJJReviewPoseData R15Run(TFunctionRef<FRomBones(double)> Motion, int32 Rate = 30, double Seconds = 0.2)
    {
        TArray<FRomBones> Frames;
        const int32 Count = FMath::RoundToInt32(Seconds * Rate) + 1;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            Frames.Add(Motion(static_cast<double>(Index) / Rate));
        }
        return RomClip(Frames, Rate);
    }

    FRomBones R15Head(double Degrees)
    {
        return RomTurn(RomRest(), RomNames({ TEXT("head") }), TEXT("head"), FVector::ZAxisVector, Degrees);
    }

    TArray<FJJReviewCheckResult> R15Check(const FJJReviewPoseData& Pose, const TCHAR* Standard = TEXT("female"),
        const FJJReviewProfileSettings& Profile = RomOnly({ TEXT("body_speed") }))
    {
        return JJAnimReviewChecks::Evaluate(Pose, Profile, RomContext(Standard));
    }

    // "warning head; ..." for flagged rows.
    FString R15Levels(const TArray<FJJReviewCheckResult>& Rows)
    {
        TArray<FString> Result;
        for (const FJJReviewCheckResult& Row : RomFlagged(Rows))
        {
            Result.Add(Row.Status + TEXT(" ") + Row.Bone.ToString());
        }
        return FString::Join(Result, TEXT("; "));
    }

    const FJJReviewCheckResult* R15Part(const TArray<FJJReviewCheckResult>& Rows, const TCHAR* Part, const TCHAR* Bone)
    {
        return Rows.FindByPredicate([&](const FJJReviewCheckResult& Row)
        {
            return Row.Bone == FName(Bone) && Row.Message.StartsWith(FString(Part) + TEXT(" 속도("));
        });
    }

    // Two samples 0.125 s apart with the left hand moved along Y: the speed is exact in binary.
    FJJReviewPoseData R15Slide(double Centimeters)
    {
        const TArray<FName> Hand = RomNames({ TEXT("hand_l") });
        return RomPose({ RomRest(), RomMove(RomRest(), FVector(0, Centimeters, 0), &Hand) }, { 0.0, 0.125 }, 8);
    }
}

using namespace JJAnimReviewKitR15TestsPrivate;

// test_speed.py: part, size and side of each speed at 30 and 60 fps.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR15SpeedTest, "JJAnimReviewKit.R15.SpeedsAndSides", R15TestFlags)

bool FJJAnimReviewR15SpeedTest::RunTest(const FString& Parameters)
{
    const FRomBones Rest = RomRest();
    int32 Checked = 0;
    // Peak speed of one row. Index follows the part order: 0..4 whole body, 5..13 left, 14..22 right.
    auto Speeds = [](const FJJReviewPoseData& Pose)
    {
        return JJAnimReviewBodySpeed::FindPeaks(Pose, Pose.Samples.Num(), TEXT("female"));
    };
    auto Top = [&](const TArray<JJAnimReviewBodySpeed::FPeak>& Peaks, int32 Index, double Want, int32 Rate)
    {
        const double Got = Peaks.IsValidIndex(Index) ? Peaks[Index].Speed : -1;
        TestTrue(FString::Printf(TEXT("%d fps part %d wanted %.2f got %.3f"), Rate, Index, Want, Got), FMath::Abs(Got - Want) <= Want * 0.01);
        ++Checked;
    };
    TArray<FName> All;
    Rest.GetKeys(All);
    TArray<FName> Upper;
    for (const FName Name : All)
    {
        const FString Text = Name.ToString();
        if (Text != TEXT("pelvis") && !Text.StartsWith(TEXT("thigh")) && !Text.StartsWith(TEXT("calf")) && !Text.StartsWith(TEXT("foot")))
        {
            Upper.Add(Name);
        }
    }
    for (const int32 Rate : { 30, 60 })
    {
        Top(Speeds(R15Run([&](double T) { return RomMove(Rest, FVector(0, 1500 * T, 0)); }, Rate)), 0, 15, Rate);
        Top(Speeds(R15Run([&](double T) { return RomMove(Rest, FVector(0, 0, 500 * T)); }, Rate)), 1, 5, Rate);
        Top(Speeds(R15Run([&](double T) { return RomTurn(Rest, All, TEXT("pelvis"), FVector::ZAxisVector, 900 * T); }, Rate)), 2, 900, Rate);
        Top(Speeds(R15Run([&](double T) { return R15Head(600 * T); }, Rate)), 3, 600, Rate);
        Top(Speeds(R15Run([&](double T) { return RomTurn(Rest, Upper, TEXT("spine_05"), FVector::ZAxisVector, 600 * T); }, Rate)), 4, 600, Rate);

        for (int32 Side = 0; Side < 2; ++Side)
        {
            const FString Suffix = Side == 0 ? TEXT("_l") : TEXT("_r");
            const int32 First = Side == 0 ? 5 : 14;
            const int32 Other = Side == 0 ? 14 : 5;
            struct FCase
            {
                int32 Part;
                TArray<const TCHAR*> Bones;
                FVector Axis;
                double Want;
            };
            const TArray<FCase> Cases =
            {
                { 0, { TEXT("upperarm"), TEXT("lowerarm"), TEXT("hand") }, FVector::ZAxisVector, 500 },
                { 1, { TEXT("lowerarm"), TEXT("hand") }, FVector::ZAxisVector, 500 },
                { 2, { TEXT("hand") }, FVector::XAxisVector, 800 },
                { 3, { TEXT("hand") }, FVector::ZAxisVector, 500 },
                { 5, { TEXT("thigh"), TEXT("calf"), TEXT("foot") }, FVector::YAxisVector, 500 },
                { 6, { TEXT("calf"), TEXT("foot") }, FVector::XAxisVector, 500 },
                { 7, { TEXT("foot") }, FVector::XAxisVector, 500 }
            };
            for (const FCase& Case : Cases)
            {
                TArray<FName> Names;
                for (const TCHAR* Bone : Case.Bones)
                {
                    Names.Add(FName(*(Bone + Suffix)));
                }
                const TArray<JJAnimReviewBodySpeed::FPeak> Peaks = Speeds(R15Run([&](double T)
                {
                    return RomTurn(Rest, Names, Names[0], Case.Axis, Case.Want * T);
                }, Rate));
                Top(Peaks, First + Case.Part, Case.Want, Rate);
                TestTrue(FString::Printf(TEXT("The other side stays still for part %d"), Case.Part),
                    Peaks.IsValidIndex(Other + Case.Part) && Peaks[Other + Case.Part].Speed < 1);
            }
            for (const TPair<int32, const TCHAR*> Slide : { TPair<int32, const TCHAR*>(4, TEXT("hand")), TPair<int32, const TCHAR*>(8, TEXT("foot")) })
            {
                const TArray<FName> Names = { FName(*(Slide.Value + Suffix)) };
                Top(Speeds(R15Run([&](double T) { return RomMove(Rest, FVector(0, 2000 * T, 0), &Names); }, Rate)), First + Slide.Key, 20, Rate);
            }
        }
    }
    const TArray<JJAnimReviewBodySpeed::FPeak> Carried = Speeds(R15Run([&](double T) { return RomMove(Rest, FVector(0, 1500 * T, 0)); }));
    for (int32 Index = 1; Index < Carried.Num(); ++Index)
    {
        TestTrue(FString::Printf(TEXT("Carrying the whole body moves no joint (part %d: %g)"), Index, Carried[Index].Speed), Carried[Index].Speed < 1.e-3);
    }
    TestEqual(TEXT("Twenty three parts"), Carried.Num(), 23);
    AddInfo(FString::Printf(TEXT("%d speed checks"), Checked));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR15LevelTest, "JJAnimReviewKit.R15.LevelsAndMessages", R15TestFlags)

bool FJJAnimReviewR15LevelTest::RunTest(const FString& Parameters)
{
    const FRomBones Rest = RomRest();
    auto Head = [](double Speed, const TCHAR* Standard = TEXT("female"))
    {
        return R15Levels(R15Check(R15Run([Speed](double T) { return R15Head(Speed * T); }), Standard));
    };
    for (const TCHAR* Standard : R15Standards)
    {
        TestEqual(TEXT("A still clip is clean"), R15Levels(R15Check(R15Run([&](double) { return Rest; }), Standard)), FString());
    }
    TestEqual(TEXT("1.49x"), Head(780 * 1.49), FString());
    TestEqual(TEXT("1.51x"), Head(780 * 1.51), FString(TEXT("warning head")));
    TestEqual(TEXT("1.99x"), Head(780 * 1.99), FString(TEXT("warning head")));
    TestEqual(TEXT("2.01x"), Head(780 * 2.01), FString(TEXT("failed head")));
    TestEqual(TEXT("Machine allows twice as much"), Head(780 * 2.01, TEXT("machine")), FString());

    // Exactly on a boundary is not past it. Female hand limit is 12 m/s.
    TestEqual(TEXT("Exactly 150%"), R15Levels(R15Check(R15Slide(225))), FString());
    TArray<FJJReviewCheckResult> Rows = RomFlagged(R15Check(R15Slide(300)));
    TestTrue(TEXT("Exactly 200% only warns: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("warning")
        && Rows[0].Measured == 200.0 && Rows[0].Threshold == 150 && Rows[0].Unit == TEXT("%")
        && Rows[0].Message == TEXT("손 속도(기준 12m/s) | 실제 24.0m/s"));
    Rows = RomFlagged(R15Check(R15Slide(301)));
    TestTrue(TEXT("Past 200% fails: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("failed") && Rows[0].Threshold == 200);

    FJJReviewProfileSettings Profile = RomOnly({ TEXT("body_speed") });
    Profile.Checks[TEXT("body_speed")].Threshold = 50;
    TestEqual(TEXT("Extra moves the warning to 200%"), R15Levels(R15Check(R15Slide(300), TEXT("female"), Profile)), FString());
    Rows = RomFlagged(R15Check(R15Slide(375), TEXT("female"), Profile));
    TestTrue(TEXT("250% is the moved failure boundary: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("warning") && Rows[0].Threshold == 200);
    Rows = RomFlagged(R15Check(R15Slide(376), TEXT("female"), Profile));
    TestTrue(TEXT("Past it fails: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("failed") && Rows[0].Threshold == 250);
    Profile.Checks[TEXT("body_speed")].Severity = TEXT("warning");
    Rows = RomFlagged(R15Check(R15Slide(376), TEXT("female"), Profile));
    TestTrue(TEXT("Severity warning: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("warning"));

    // Travel, jump and whole-body rotation never fail; they share the pelvis and stay three findings.
    TArray<FName> All;
    Rest.GetKeys(All);
    TArray<FJJReviewCheckResult> Whole = RomFlagged(R15Check(R15Run([&](double T)
    {
        return RomMove(RomTurn(Rest, All, TEXT("pelvis"), FVector::ZAxisVector, 2500 * T), FVector(0, 6000 * T, 2000 * T));
    })));
    // Turning the body also moves hands and feet relative to the pelvis; only the pelvis rows matter here.
    Whole.RemoveAll([](const FJJReviewCheckResult& Row)
    {
        return Row.Bone != TEXT("pelvis");
    });
    TestEqual(TEXT("Three whole-body rows: ") + RomRows(Whole), Whole.Num(), 3);
    for (const TCHAR* Part : { TEXT("몸 이동"), TEXT("위로 뛰어오름"), TEXT("몸 전체 회전") })
    {
        const FJJReviewCheckResult* Row = R15Part(Whole, Part, TEXT("pelvis"));
        TestTrue(FString::Printf(TEXT("%s only warns at 150: %s"), Part, *RomRows(Whole)), Row && Row->Status == TEXT("warning") && Row->Threshold == 150);
    }
    const FJJReviewCheckResult* Travel = R15Part(Whole, TEXT("몸 이동"), TEXT("pelvis"));
    TestTrue(TEXT("Fraction limit has one decimal: ") + RomRows(Whole), Travel && Travel->Message == TEXT("몸 이동 속도(기준 9.7m/s) | 실제 60.0m/s"));
    const TArray<FJJReviewFinding> Findings = JJAnimReviewFindings::Group(Whole);
    TestEqual(TEXT("Pelvis parts are separate findings"), Findings.Num(), 3);
    TestTrue(TEXT("Falling is not judged"), R15Part(R15Check(R15Run([&](double T) { return RomMove(Rest, FVector(0, 0, -2000 * T)); })),
        TEXT("위로 뛰어오름"), TEXT("pelvis")) == nullptr);

    // Wrist and hand share hand_l.
    const TArray<FName> Hand = RomNames({ TEXT("hand_l") });
    const TArray<FJJReviewCheckResult> Both = RomFlagged(R15Check(R15Run([&](double T)
    {
        return RomMove(RomTurn(Rest, Hand, TEXT("hand_l"), FVector::ZAxisVector, 2410 * T), FVector(0, 2000 * T, 0), &Hand);
    })));
    const FJJReviewCheckResult* Wrist = R15Part(Both, TEXT("손목"), TEXT("hand_l"));
    TestTrue(TEXT("Wrist message: ") + RomRows(Both), Wrist && Wrist->Message == TEXT("손목 속도(기준 1000도/s) | 실제 2410도/s"));
    const TArray<FJJReviewFinding> Pair = JJAnimReviewFindings::Group(Both);
    TestTrue(TEXT("Wrist and hand stay apart"), Pair.Num() == 2 && Pair[0].Axis != Pair[1].Axis
        && Pair.ContainsByPredicate([](const FJJReviewFinding& Item) { return Item.Axis == TEXT("손목 속도(기준 1000도/s)"); }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR15WindowTest, "JJAnimReviewKit.R15.WindowsAndSamples", R15TestFlags)

bool FJJAnimReviewR15WindowTest::RunTest(const FString& Parameters)
{
    const FRomBones Fast = R15Head(120);
    const FRomBones Faster = R15Head(-120);
    const FRomBones Rest = RomRest();
    // Two equally fast bursts: one row, the earlier start, its two ends in source frames.
    auto Bursts = [](const TArray<FRomBones>& Frames)
    {
        return RomFlagged(R15Check(RomPose(Frames, RomTimes(Frames.Num(), 30), 30, 100)));
    };
    // Sample times exact in binary, so both bursts have the identical speed.
    TArray<FJJReviewCheckResult> Rows = RomFlagged(R15Check(RomPose({ Rest, R15Head(170), R15Head(170), Rest }, { 0.0, 0.125, 0.25, 0.375 }, 8, 100)));
    TestTrue(TEXT("Tie takes the earlier window: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].StartFrame == 100 && Rows[0].EndFrame == 101);
    Rows = Bursts({ Rest, Rest, R15Head(90), R15Head(90), R15Head(90), Faster, Faster });
    TestTrue(TEXT("Only the fastest window: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].StartFrame == 103 && Rows[0].EndFrame == 105);
    // 60 fps uses four intervals.
    Rows = RomFlagged(R15Check(RomClip({ Rest, Rest, Rest, Rest, R15Head(120), R15Head(120) }, 60)));
    TestTrue(TEXT("Window of four intervals at 60 fps: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].StartFrame == 0 && Rows[0].EndFrame == 4);

    auto Skipped = [this](const TCHAR* Label, const TArray<FJJReviewCheckResult>& Results)
    {
        const bool bOk = Results.ContainsByPredicate([](const FJJReviewCheckResult& Row)
        {
            return Row.Check == TEXT("body_speed") && Row.Status == TEXT("skipped") && Row.Message.Contains(TEXT("1/15"));
        }) && RomFlagged(Results).IsEmpty();
        TestTrue(FString::Printf(TEXT("%s: %s"), Label, *RomRows(Results)), bOk);
    };
    Skipped(TEXT("Shorter than the window"), R15Check(RomClip({ Rest, Fast })));
    Skipped(TEXT("One sample"), R15Check(RomClip({ Rest })));
    const TArray<FJJReviewCheckResult> Empty = R15Check(RomClip({}));
    Skipped(TEXT("No samples"), Empty);
    TestTrue(TEXT("No samples still fails as input: ") + RomRows(Empty), Empty.ContainsByPredicate([](const FJJReviewCheckResult& Row)
    {
        return Row.Check == TEXT("input") && Row.Status == TEXT("failed");
    }));
    for (const FJJReviewCheckResult& Row : R15Check(RomClip({ Rest })))
    {
        TestFalse(TEXT("No generic sample warning: ") + Row.Message, Row.Message.Contains(TEXT("fewer than two")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR15SkipsTest, "JJAnimReviewKit.R15.SkipsAndJointRangeUnchanged", R15TestFlags)

bool FJJAnimReviewR15SkipsTest::RunTest(const FString& Parameters)
{
    // Fast and past the neck range.
    const FJJReviewPoseData Pose = R15Run([](double T) { return R15Head(1800 * T); }, 30, 0.1);
    const FJJReviewProfileSettings Both = RomOnly({ TEXT("joint_range"), TEXT("body_speed") });
    auto Reason = [](const TArray<FJJReviewCheckResult>& Rows, const TCHAR* Check)
    {
        const FJJReviewCheckResult* Row = Rows.FindByPredicate([&](const FJJReviewCheckResult& Item)
        {
            return Item.Check == Check && Item.Status == TEXT("skipped");
        });
        return Row ? Row->Message : FString();
    };
    auto Same = [&](const TCHAR* Label, const FJJReviewProfileSettings& Profile, const FJJReviewCheckContext& Context)
    {
        const TArray<FJJReviewCheckResult> Rows = JJAnimReviewChecks::Evaluate(Pose, Profile, Context);
        const FString Joint = Reason(Rows, TEXT("joint_range"));
        TestTrue(FString::Printf(TEXT("%s: %s"), Label, *RomRows(Rows)), !Joint.IsEmpty() && Joint == Reason(Rows, TEXT("body_speed")));
    };
    Same(TEXT("No standard"), Both, RomContext(TEXT("none")));
    FJJReviewProfileSettings Turned = Both;
    Turned.ForwardYawOffset = -90;
    Same(TEXT("Other front"), Turned, RomContext());
    FRomBones Missing = RomRest();
    Missing.Remove(TEXT("foot_r"));
    Same(TEXT("Missing bone"), Both, RomContext(TEXT("female"), Missing));
    Same(TEXT("Reference out of range"), Both, RomContext(TEXT("female"),
        RomTurn(RomRest(), RomNames({ TEXT("calf_l"), TEXT("foot_l") }), TEXT("calf_l"), FVector::XAxisVector, 30)));

    FJJReviewProfileSettings Ignore = RomOnly({ TEXT("body_speed") });
    Ignore.IgnoredBones = { TEXT("head") };
    TestEqual(TEXT("IgnoredBones"), R15Levels(R15Check(Pose, TEXT("female"), Ignore)), FString());
    FJJReviewCheckContext Skip = RomContext();
    FJJReviewSkippedCheck& Entry = Skip.SkipChecks.AddDefaulted_GetRef();
    Entry.Check = TEXT("body_speed");
    Entry.Reason = TEXT("heavy attack");
    const TArray<FJJReviewCheckResult> Skipped = JJAnimReviewChecks::Evaluate(Pose, Both, Skip);
    TestTrue(TEXT("-Skip body_speed only: ") + RomRows(Skipped), Reason(Skipped, TEXT("body_speed")) == TEXT("heavy attack")
        && Reason(Skipped, TEXT("joint_range")).IsEmpty());

    auto JointRows = [](const TArray<FJJReviewCheckResult>& Rows)
    {
        return RomRows(Rows.FilterByPredicate([](const FJJReviewCheckResult& Row)
        {
            return Row.Check == TEXT("joint_range");
        }));
    };
    const FString Alone = JointRows(JJAnimReviewChecks::Evaluate(Pose, RomOnly({ TEXT("joint_range") }), RomContext()));
    TestTrue(TEXT("The pose also breaks the neck range: ") + Alone, Alone.Contains(TEXT("head")));
    TestEqual(TEXT("joint_range is the same with and without body_speed"), JointRows(JJAnimReviewChecks::Evaluate(Pose, Both, RomContext())), Alone);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR15FindingsTest, "JJAnimReviewKit.R15.SourceAndPreviousComparison", R15TestFlags)

bool FJJAnimReviewR15FindingsTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewFindings;
    // Hand speed in percent of the female 12 m/s: 150 cm per 0.125 s is 100%.
    auto Hand = [](double Percent)
    {
        return Group(RomFlagged(R15Check(R15Slide(1.5 * Percent))));
    };
    TArray<FJJReviewFinding> Current = Hand(240);
    Compare(Current, Hand(240), nullptr, nullptr, TEXT("take_1"));
    TestTrue(TEXT("Same speed as the source is folded"), Current.Num() == 1 && Current[0].bInSource && CheckStatus(Current, {}) == TEXT("passed"));
    Current = Hand(300);
    Compare(Current, Hand(240), nullptr, nullptr, TEXT("take_1"));
    TestTrue(TEXT("Faster than the source fails"), Current.Num() == 1 && !Current[0].bInSource && CheckStatus(Current, {}) == TEXT("failed"));
    TestTrue(TEXT("Percent needs ten percent and half a point"), !IsWorse(240.4, 240, TEXT("%")) && !IsWorse(263, 240, TEXT("%")) && IsWorse(265, 240, TEXT("%")));

    FJJReviewBundle Previous;
    auto Against = [&Previous](TArray<FJJReviewFinding> Now, const TArray<FJJReviewFinding>& Before)
    {
        Previous.Findings = Before;
        for (FJJReviewFinding& Finding : Previous.Findings)
        {
            Finding.FirstSeenTake = TEXT("take_1");
        }
        Compare(Now, {}, &Previous.Findings, &Previous, TEXT("take_2"));
        return Now.Num() == 1 ? Now[0].State : FString::FromInt(Now.Num());
    };
    TestEqual(TEXT("New"), Against(Hand(240), {}), FString(TEXT("new")));
    TestEqual(TEXT("Worse"), Against(Hand(300), Hand(240)), FString(TEXT("worse")));
    TestEqual(TEXT("Same"), Against(Hand(245), Hand(240)), FString(TEXT("same")));
    TestEqual(TEXT("Better"), Against(Hand(180), Hand(240)), FString(TEXT("better")));
    TestEqual(TEXT("Gone"), Against({}, Hand(240)), FString(TEXT("gone")));

    FJJReviewBundle Bundle;
    Bundle.Asset = TEXT("/Game/ClaudeTest/Fake.Fake");
    Bundle.Checks = RomFlagged(R15Check(R15Slide(361.5)));
    Bundle.Findings = Group(Bundle.Checks);
    const FString Markdown = JJAnimReviewModel::MakeMarkdown(Bundle);
    TestTrue(TEXT("Summary line: ") + Markdown, Markdown.Contains(TEXT("failed body_speed hand_l 손 속도(기준 12m/s)"))
        && Markdown.Contains(TEXT("241.0% / 200.0")));
    return true;
}

// Real stored poses against speed.py --json. Needs -JJRomGolden=.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR15ScriptTest, "JJAnimReviewKit.R15.PlayerClipsMatchSpeedPy", R15TestFlags)

bool FJJAnimReviewR15ScriptTest::RunTest(const FString& Parameters)
{
    FString Folder;
    if (!RomGoldenFolder(Folder))
    {
        AddInfo(TEXT("No -JJRomGolden= folder given; nothing checked."));
        return true;
    }
    FString Error;
    TStrongObjectPtr<UAnimSequence> Animation;
    FJJReviewProfileSettings Shipped;
    for (const TCHAR* Standard : R15Standards)
    {
        const TSharedPtr<FJsonObject> Golden = RomReadJson(Folder / FString::Printf(TEXT("speed_%s.json"), Standard));
        if (!TestTrue(FString(TEXT("Script output exists: ")) + Standard, Golden.IsValid()))
        {
            continue;
        }
        int32 Clips = 0;
        int32 Rows = 0;
        int32 Bad = 0;
        int32 OtherWindows = 0;
        double MaxSpeed = 0;
        double MaxRatio = 0;
        for (const auto& Pair : Golden->Values)
        {
            const FString Clip(*Pair.Key);
            const TSharedPtr<FJsonObject> Expected = Pair.Value->AsObject();
            FJJReviewPoseData Pose;
            FString Asset;
            if (!RomStoredPose(Clip, static_cast<int32>(Expected->GetNumberField(TEXT("take"))), Pose, Asset, Error))
            {
                AddError(FString::Printf(TEXT("%s: cannot read the stored pose: %s"), *Clip, *Error));
                continue;
            }
            if (!Animation.IsValid())
            {
                Animation.Reset(JJAnimReviewEngineCompat::LoadAnimation(Asset, Error));
                bool bEstimated = false;
                if (!TestTrue(TEXT("Clip and its profile load: ") + Error, Animation.IsValid()
                    && JJAnimReviewEngineCompat::ResolveProfile(Animation.Get(), TEXT(""), Shipped, bEstimated, Error)))
                {
                    return false;
                }
            }
            FJJReviewProfileSettings Profile = Shipped;
            Profile.Checks.Reset();
            Profile.Checks.Add(TEXT("body_speed"), Shipped.Checks.FindChecked(TEXT("body_speed")));
            const TArray<FJJReviewCheckResult> Results = JJAnimReviewChecks::Evaluate(Pose, Profile,
                JJAnimReviewEngineCompat::CheckContext(Animation.Get(), Profile, Standard));
            ++Clips;
            for (const FJJReviewCheckResult& Result : Results)
            {
                if (Result.Status == TEXT("skipped"))
                {
                    AddError(FString::Printf(TEXT("%s %s: body_speed skipped: %s"), Standard, *Clip, *Result.Message));
                    ++Bad;
                }
            }
            TSet<const FJJReviewCheckResult*> Matched;
            for (const auto& Value : Expected->GetArrayField(TEXT("rows")))
            {
                const TSharedPtr<FJsonObject> Row = Value->AsObject();
                FString Name = Row->GetStringField(TEXT("name"));
                Name.RemoveFromStart(TEXT("왼쪽 "));
                Name.RemoveFromStart(TEXT("오른쪽 "));
                const FString Bone = Row->GetStringField(TEXT("bone"));
                const FJJReviewCheckResult* Found = R15Part(Results, *Name, *Bone);
                const double Speed = Row->GetNumberField(TEXT("speed"));
                const double Limit = Row->GetNumberField(TEXT("limit"));
                const FString Level = Row->GetStringField(TEXT("level")) == TEXT("실패") ? TEXT("failed") : TEXT("warning");
                ++Rows;
                if (!Found)
                {
                    AddError(FString::Printf(TEXT("%s %s: only the script reports %s %s %.3f"), Standard, *Clip, *Bone, *Name, Speed));
                    ++Bad;
                    continue;
                }
                Matched.Add(Found);
                const double KitSpeed = Found->Measured / 100.0 * Limit;
                const double Relative = FMath::Abs(KitSpeed - Speed) / Speed * 100.0;
                MaxSpeed = FMath::Max(MaxSpeed, Relative);
                MaxRatio = FMath::Max(MaxRatio, FMath::Abs(Found->Measured / 100.0 - Row->GetNumberField(TEXT("ratio"))));
                if (Relative > 0.5 || Found->Status != Level)
                {
                    AddError(FString::Printf(TEXT("%s %s %s %s: script %s %.3f, kit %s %.3f"), Standard, *Clip, *Bone, *Name,
                        *Level, Speed, *Found->Status, KitSpeed));
                    ++Bad;
                }
                const int32 Peak = static_cast<int32>(Row->GetNumberField(TEXT("peak")));
                OtherWindows += Pose.Samples.IsValidIndex(Peak) && Pose.Samples[Peak].SourceFrame == Found->StartFrame ? 0 : 1;
            }
            for (const FJJReviewCheckResult& Result : Results)
            {
                if (!Result.Bone.IsNone() && !Matched.Contains(&Result))
                {
                    AddError(FString::Printf(TEXT("%s %s: only the kit reports %s %s"), Standard, *Clip, *Result.Bone.ToString(), *Result.Message));
                    ++Bad;
                }
            }
        }
        AddInfo(FString::Printf(TEXT("SPEEDSUMMARY %s clips=%d scriptRows=%d mismatches=%d otherPeakWindows=%d maxSpeedDifferencePercent=%.5f maxRatioDifference=%.5f"),
            Standard, Clips, Rows, Bad, OtherWindows, MaxSpeed, MaxRatio));
        TestTrue(TEXT("Player clips were compared"), Clips > 0);
    }
    return true;
}

#endif
