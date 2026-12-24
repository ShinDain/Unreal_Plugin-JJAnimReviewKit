#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimMontage.h"
#include "JJAnimReviewCommandlet.h"
#include "JJAnimReviewFindings.h"
#include "JJAnimReviewJointRange.h"
#include "JJAnimReviewKitRomTestPose.h"
#include "JJAnimReviewService.h"
#include "JJAnimReviewStore.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace JJAnimReviewKitR14TestsPrivate
{
    using namespace JJAnimReviewKitRomTestPose;

    constexpr EAutomationTestFlags R14TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

    const FString R14Idle = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle");
    const FString R14Walk = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");
    const FString R14Mannequin = TEXT("/Game/GASP/Characters/UEFN_Mannequin/Meshes/SK_UEFN_Mannequin.SK_UEFN_Mannequin");
    const FString R14Fake = TEXT("/Game/ClaudeTest/Fake.Fake");
    const TCHAR* R14Standards[] = { TEXT("female"), TEXT("male"), TEXT("machine") };

    // Rest pose with one left joint turned to a known angle.
    FRomBones R14Wrist(double Degrees)
    {
        return RomTurn(RomRest(), RomNames({ TEXT("hand_l") }), TEXT("hand_l"), FVector::YAxisVector, Degrees);
    }

    FRomBones R14KneeBack(double Degrees)
    {
        return RomTurn(RomRest(), RomNames({ TEXT("calf_l"), TEXT("foot_l") }), TEXT("calf_l"), FVector::XAxisVector, Degrees);
    }

    FRomBones R14Elbow(double Degrees)
    {
        return RomTurn(RomRest(), RomNames({ TEXT("lowerarm_l"), TEXT("hand_l") }), TEXT("lowerarm_l"), FVector::ZAxisVector, Degrees);
    }

    FRomBones R14ShoulderBack(double Degrees)
    {
        return RomTurn(RomRest(), RomNames({ TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l") }), TEXT("upperarm_l"), FVector::ZAxisVector, -Degrees);
    }

    TArray<FJJReviewCheckResult> R14Run(const FJJReviewPoseData& Pose, const TCHAR* Standard = TEXT("female"))
    {
        return JJAnimReviewChecks::Evaluate(Pose, RomOnly({ TEXT("joint_range") }), RomContext(Standard));
    }

    // Three samples of one posture at 30 fps.
    TArray<FJJReviewCheckResult> R14Held(const FRomBones& Bones, const TCHAR* Standard = TEXT("female"))
    {
        return R14Run(RomClip({ Bones, Bones, Bones }), Standard);
    }

    FString R14Write(const TSharedPtr<FJsonObject>& Object)
    {
        FString Out;
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
        return Out;
    }

    TSharedPtr<FJsonObject> R14Parse(const FString& Json)
    {
        TSharedPtr<FJsonObject> Object;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        return Object;
    }

    FJJReviewBundle R14Bundle()
    {
        FJJReviewBundle Bundle;
        Bundle.Asset = R14Fake;
        Bundle.Clip.Asset = R14Fake;
        Bundle.TakeNumber = 1;
        Bundle.Take = TEXT("take_1");
        Bundle.ContentId = TEXT("pose_md5_v2:00000000000000000000000000000014");
        Bundle.CreatedUtc = TEXT("2026-12-24T00:00:00Z");
        Bundle.UpdatedUtc = Bundle.CreatedUtc;
        return Bundle;
    }

    // The shape an older writer produced.
    TSharedPtr<FJsonObject> R14AsOld(const FJJReviewBundle& Bundle, int32 Version)
    {
        FString Json;
        JJAnimReviewModel::ToJson(Bundle, Json);
        const TSharedPtr<FJsonObject> Object = R14Parse(Json);
        Object->SetNumberField(TEXT("schemaVersion"), Version);
        Object->SetArrayField(TEXT("poseDifferences"), {});
        for (const auto& Value : Object->GetArrayField(TEXT("annotations")))
        {
            const TSharedPtr<FJsonObject> Note = Value->AsObject();
            Note->RemoveField(TEXT("replies"));
            Note->RemoveField(TEXT("poseResults"));
            Note->SetStringField(TEXT("reply"), TEXT(""));
            Note->SetStringField(TEXT("direction"), TEXT(""));
            Note->SetStringField(TEXT("amount"), TEXT(""));
            Note->SetBoolField(TEXT("bFromPreviousVersion"), false);
        }
        const TSharedPtr<FJsonObject> Profile = Object->GetObjectField(TEXT("profileSettings"));
        Profile->RemoveField(TEXT("jointStandard"));
        Profile->GetObjectField(TEXT("checks"))->RemoveField(TEXT("joint_range"));
        Profile->GetObjectField(TEXT("checks"))->RemoveField(TEXT("body_speed"));
        const TSharedPtr<FJsonObject> Clip = Object->GetObjectField(TEXT("clip"));
        Clip->RemoveField(TEXT("jointStandard"));
        Clip->SetNumberField(TEXT("schemaVersion"), 1);
        if (Version <= 3)
        {
            for (const auto& Value : Object->GetArrayField(TEXT("annotations")))
            {
                Value->AsObject()->RemoveField(TEXT("author"));
                Value->AsObject()->RemoveField(TEXT("reply"));
            }
        }
        if (Version == 2)
        {
            Object->RemoveField(TEXT("clip"));
            Object->RemoveField(TEXT("findings"));
            Object->RemoveField(TEXT("takeDifferences"));
            Profile->RemoveField(TEXT("ignoredBones"));
            Profile->RemoveField(TEXT("bGroundFromClip"));
            for (const auto& Entry : Profile->GetObjectField(TEXT("checks"))->Values)
            {
                Entry.Value->AsObject()->RemoveField(TEXT("severity"));
            }
        }
        return Object;
    }

    bool R14Reads(const FString& Json, FJJReviewBundle& Bundle, FString& Error)
    {
        return JJAnimReviewModel::FromJson(Json, Bundle, Error) && JJAnimReviewModel::ValidateBundle(Bundle, Error);
    }

    FString R14Text(const FString& Path)
    {
        FString Text;
        FFileHelper::LoadFileToString(Text, *Path);
        return Text;
    }

    FString R14Root(const FString& Output)
    {
        FString Root;
        FString Error;
        FJJAnimReviewStore::ResolveOutputRoot(Output, Root, Error);
        return Root;
    }

    FRomBones R14Skeleton(const USkeleton* Skeleton)
    {
        const FReferenceSkeleton& Reference = Skeleton->GetReferenceSkeleton();
        TArray<FTransform> Components = Reference.GetRefBonePose();
        FRomBones Result;
        for (int32 Index = 0; Index < Components.Num(); ++Index)
        {
            const int32 Parent = Reference.GetParentIndex(Index);
            if (Parent != INDEX_NONE)
            {
                Components[Index] = Components[Index] * Components[Parent];
            }
            Result.Add(Reference.GetBoneName(Index), Components[Index]);
        }
        return Result;
    }

    // Angles of one posture on the given skeleton, in the script's order.
    TArray<double> R14Angles(const FRomBones& Reference, const FRomBones& Posture)
    {
        FJJReviewPoseData Pose;
        FJJReviewPoseSample Sample;
        for (const auto& Entry : Reference)
        {
            Pose.BoneNames.Add(Entry.Key);
            Sample.ComponentTransforms.Add(FJJReviewTransform::FromTransform(Posture.FindChecked(Entry.Key)));
        }
        Pose.Samples.Add(Sample);
        TArray<JJAnimReviewJointRange::FJoint> Joints;
        JJAnimReviewJointRange::Measure(Pose, 1, TEXT("female"), Reference, Joints);
        TArray<double> Result;
        for (const auto& Joint : Joints)
        {
            Result.Add(Joint.Angles[0]);
        }
        return Result;
    }
}

using namespace JJAnimReviewKitR14TestsPrivate;

// test_rom.py: sign, size and side of every measured angle on the real mannequin reference pose.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14DirectionsTest, "JJAnimReviewKit.R14.AngleDirections", R14TestFlags)

bool FJJAnimReviewR14DirectionsTest::RunTest(const FString& Parameters)
{
    const USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, *R14Mannequin);
    if (!Skeleton)
    {
        AddWarning(TEXT("The mannequin skeleton is not in this project; nothing checked."));
        return true;
    }
    const FRomBones Rest = R14Skeleton(Skeleton);
    const TArray<double> Base = R14Angles(Rest, Rest);
    if (!TestEqual(TEXT("All thirty angles are measured"), Base.Num(), 30))
    {
        return false;
    }

    // The reference pose is inside every range for all three standards.
    for (const TCHAR* Standard : R14Standards)
    {
        TArray<JJAnimReviewJointRange::FJoint> Joints;
        FJJReviewPoseData Empty;
        for (const auto& Entry : Rest)
        {
            Empty.BoneNames.Add(Entry.Key);
        }
        const FString Reason = JJAnimReviewJointRange::Measure(Empty, 0, Standard, Rest, Joints);
        TestTrue(FString::Printf(TEXT("%s accepts the reference pose: %s"), Standard, *Reason), Reason.IsEmpty());
    }

    int32 Checked = 0;
    auto Want = [&](const TCHAR* Label, const FRomBones& Posture, int32 Index, double Delta, double Tolerance)
    {
        const double Got = R14Angles(Rest, Posture)[Index] - Base[Index];
        TestTrue(FString::Printf(TEXT("%s [%d] wanted %.1f got %.2f"), Label, Index, Delta, Got), FMath::Abs(Got - Delta) < Tolerance);
        ++Checked;
    };
    auto At = [&Rest](const FString& Name)
    {
        return Rest.FindChecked(FName(*Name)).GetLocation();
    };
    const FVector Front(0, 1, 0);
    const FVector Left(1, 0, 0);
    const FVector Up(0, 0, 1);
    const TArray<FName> Head = RomNames({ TEXT("head") });
    TArray<FName> Upper;
    for (const auto& Entry : Rest)
    {
        const FString Name = Entry.Key.ToString();
        if (Name == TEXT("spine_05") || Name == TEXT("head") || Name.StartsWith(TEXT("clavicle"))
            || Name.StartsWith(TEXT("upperarm")) || Name.StartsWith(TEXT("lowerarm")) || Name.StartsWith(TEXT("hand")))
        {
            Upper.Add(Entry.Key);
        }
    }
    // Neck flex/side/turn = 0..2, waist = 3..5.
    Want(TEXT("neck flex"), RomTurn(Rest, Head, TEXT("head"), Left, -25), 0, 25, 3);
    Want(TEXT("neck turn"), RomTurn(Rest, Head, TEXT("head"), Up, 30), 2, 30, 3);
    Want(TEXT("neck side"), RomTurn(Rest, Head, TEXT("head"), Front, 20), 1, 20, 3);
    Want(TEXT("waist flex"), RomTurn(Rest, Upper, TEXT("spine_05"), Left, -30), 3, 30, 3);
    Want(TEXT("waist turn"), RomTurn(Rest, Upper, TEXT("spine_05"), Up, 30), 5, 30, 3);
    Want(TEXT("waist side"), RomTurn(Rest, Upper, TEXT("spine_05"), Front, -20), 4, 20, 3);

    for (int32 SideIndex = 0; SideIndex < 2; ++SideIndex)
    {
        const double Side = SideIndex == 0 ? 1.0 : -1.0;
        const FString Suffix = SideIndex == 0 ? TEXT("_l") : TEXT("_r");
        const int32 Offset = SideIndex == 0 ? 6 : 18;
        auto Name = [&Suffix](const TCHAR* Bone)
        {
            return FName(*(Bone + Suffix));
        };
        auto Perp = [](const FVector& V, const FVector& D)
        {
            return (V - D * FVector::DotProduct(V, D)).GetSafeNormal();
        };
        auto Turn = [&](std::initializer_list<const TCHAR*> Bones, const TCHAR* Pivot, const FVector& Axis, double Degrees)
        {
            TArray<FName> Names;
            for (const TCHAR* Bone : Bones)
            {
                Names.Add(Name(Bone));
            }
            return RomTurn(Rest, Names, Name(Pivot), Axis, Degrees);
        };
        auto P = [&](const TCHAR* Bone)
        {
            return At(Bone + Suffix);
        };
        const FVector V = (P(TEXT("lowerarm")) - P(TEXT("upperarm"))).GetSafeNormal();
        const FVector W = (P(TEXT("hand")) - P(TEXT("lowerarm"))).GetSafeNormal();
        const FVector Bend = FVector::CrossProduct(V, W);
        Want(TEXT("elbow flex"), Turn({ TEXT("lowerarm"), TEXT("hand") }, TEXT("lowerarm"), Bend, 40), Offset + 1, 40, 3);
        Want(TEXT("elbow reverse"), Turn({ TEXT("lowerarm"), TEXT("hand") }, TEXT("lowerarm"), Bend, -50), Offset + 1, -50, 3);
        const FVector H = (P(TEXT("middle_01")) - P(TEXT("hand"))).GetSafeNormal();
        FVector Palm = Perp(P(TEXT("middle_03")) - P(TEXT("middle_01")), H);
        const FVector Thumb = Perp(P(TEXT("index_01")) - P(TEXT("pinky_01")), H);
        Palm = Perp(Palm, Thumb);
        Want(TEXT("wrist palm side"), Turn({ TEXT("hand") }, TEXT("hand"), FVector::CrossProduct(Palm, H), 30), Offset + 3, 30, 5);
        Want(TEXT("wrist back side"), Turn({ TEXT("hand") }, TEXT("hand"), FVector::CrossProduct(H, Palm), 30), Offset + 3, -30, 5);
        Want(TEXT("wrist thumbward"), Turn({ TEXT("hand") }, TEXT("hand"), FVector::CrossProduct(H, Thumb), 20), Offset + 4, 20, 5);
        Want(TEXT("forearm palm up"), Turn({ TEXT("hand") }, TEXT("hand"), W, 40 * Side), Offset + 2, 40, 5);
        const double Back = R14Angles(Rest, Turn({ TEXT("upperarm"), TEXT("lowerarm"), TEXT("hand") }, TEXT("upperarm"), Left, -60))[Offset];
        TestTrue(FString::Printf(TEXT("Arm swung behind reads as shoulder back (%.1f)"), Back), Back > 25);
        Want(TEXT("hip flex"), Turn({ TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball") }, TEXT("thigh"), Left, 40), Offset + 5, 40, 3);
        Want(TEXT("hip out"), Turn({ TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball") }, TEXT("thigh"), Front, -20 * Side), Offset + 6, 20, 3);
        Want(TEXT("hip outward turn"), Turn({ TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball") }, TEXT("thigh"), Up, -20 * Side), Offset + 7, 20, 5);
        Want(TEXT("knee flex"), Turn({ TEXT("calf"), TEXT("foot"), TEXT("ball") }, TEXT("calf"), Left, -60), Offset + 8, 60, 3);
        Want(TEXT("knee reverse"), Turn({ TEXT("calf"), TEXT("foot"), TEXT("ball") }, TEXT("calf"), Left, 30), Offset + 8, -30, 6);
        Want(TEXT("ankle up"), Turn({ TEXT("foot"), TEXT("ball") }, TEXT("foot"), Left, 20), Offset + 9, 20, 3);
        Want(TEXT("ankle tilt"), Turn({ TEXT("foot"), TEXT("ball") }, TEXT("foot"), Front, 20), Offset + 10, 20, 3);
        Want(TEXT("ankle turn"), Turn({ TEXT("foot"), TEXT("ball") }, TEXT("foot"), Up, 30), Offset + 11, 30, 3);
        Want(TEXT("ankle 150"), Turn({ TEXT("foot"), TEXT("ball") }, TEXT("foot"), Left, 150), Offset + 9, 150, 3);
        const TArray<double> Wrist = R14Angles(Rest, Turn({ TEXT("hand") }, TEXT("hand"), FVector::CrossProduct(H, Thumb), 85));
        TestTrue(FString::Printf(TEXT("Wrist 85 stays thumbward (%.1f / %.1f)"), Wrist[Offset + 3], Wrist[Offset + 4]),
            FMath::Abs(Wrist[Offset + 3]) < 40 && Wrist[Offset + 4] > 75 && Wrist[Offset + 4] < 95);
    }
    AddInfo(FString::Printf(TEXT("%d angle checks"), Checked));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14HoldTest, "JJAnimReviewKit.R14.HoldAndSlack", R14TestFlags)

bool FJJAnimReviewR14HoldTest::RunTest(const FString& Parameters)
{
    const FRomBones Rest = RomRest();
    const FRomBones Knee = R14KneeBack(60);
    for (const TCHAR* Standard : R14Standards)
    {
        TestTrue(TEXT("The rest pose is clean"), RomFlagged(R14Held(Rest, Standard)).IsEmpty());
        const TArray<FJJReviewCheckResult> Rows = RomFlagged(R14Run(RomClip({ Rest, Knee, Knee }), Standard));
        TestTrue(FString::Printf(TEXT("Reverse knee fails for %s: %s"), Standard, *RomRows(Rows)),
            Rows.Num() == 1 && Rows[0].Status == TEXT("failed") && Rows[0].Bone == TEXT("calf_l") && Rows[0].Unit == TEXT("deg")
            && Rows[0].StartFrame == 1 && Rows[0].EndFrame == 2 && Rows[0].Message.StartsWith(TEXT("무릎 반대로 꺾임(기준 ")));
    }
    TestTrue(TEXT("One stray sample is ignored"), RomFlagged(R14Run(RomClip({ Rest, Knee, Rest }))).IsEmpty());
    TestTrue(TEXT("Two samples at 60 fps are too short"), RomFlagged(R14Run(RomClip({ Rest, Knee, Knee }, 60))).IsEmpty());
    TestEqual(TEXT("Three samples at 60 fps count"), RomFlagged(R14Run(RomClip({ Rest, Knee, Knee, Knee }, 60))).Num(), 1);
    TestTrue(TEXT("A single sample clip is not flagged"), RomFlagged(R14Run(RomClip({ Knee }))).IsEmpty());

    struct FCase
    {
        const TCHAR* Label;
        FRomBones Bones;
        const TCHAR* Standard;
        const TCHAR* Level;
        double Slack;
    };
    // Excess past the bound: people 20/35, elbow, knee, shoulder back and machines 10/25.
    const TArray<FCase> Cases =
    {
        { TEXT("wrist +19.9"), R14Wrist(19 + 19.9), TEXT("female"), nullptr, 0 },
        { TEXT("wrist +20.1"), R14Wrist(19 + 20.1), TEXT("female"), TEXT("warning"), 20 },
        { TEXT("wrist +34.9"), R14Wrist(19 + 34.9), TEXT("female"), TEXT("warning"), 20 },
        { TEXT("wrist +35.1"), R14Wrist(19 + 35.1), TEXT("female"), TEXT("failed"), 35 },
        { TEXT("male wrist +20.1"), R14Wrist(19 + 20.1), TEXT("male"), TEXT("warning"), 20 },
        { TEXT("knee +9.9"), R14KneeBack(2 + 9.9), TEXT("female"), nullptr, 0 },
        { TEXT("knee +10.1"), R14KneeBack(2 + 10.1), TEXT("female"), TEXT("warning"), 10 },
        { TEXT("knee +25.1"), R14KneeBack(2 + 25.1), TEXT("female"), TEXT("failed"), 25 },
        { TEXT("male knee +10.1"), R14KneeBack(1 + 10.1), TEXT("male"), TEXT("warning"), 10 },
        { TEXT("elbow +9.9"), R14Elbow(150 + 9.9), TEXT("female"), nullptr, 0 },
        { TEXT("elbow +10.1"), R14Elbow(150 + 10.1), TEXT("female"), TEXT("warning"), 10 },
        { TEXT("elbow +25.1"), R14Elbow(150 + 25.1), TEXT("female"), TEXT("failed"), 25 },
        { TEXT("shoulder +9.9"), R14ShoulderBack(60 + 9.9), TEXT("female"), nullptr, 0 },
        { TEXT("shoulder +10.1"), R14ShoulderBack(60 + 10.1), TEXT("female"), TEXT("warning"), 10 },
        { TEXT("shoulder +25.1"), R14ShoulderBack(60 + 25.1), TEXT("female"), TEXT("failed"), 25 },
        { TEXT("machine wrist +9.9"), R14Wrist(60 + 9.9), TEXT("machine"), nullptr, 0 },
        { TEXT("machine wrist +10.1"), R14Wrist(60 + 10.1), TEXT("machine"), TEXT("warning"), 10 },
        { TEXT("machine wrist +25.1"), R14Wrist(60 + 25.1), TEXT("machine"), TEXT("failed"), 25 }
    };
    for (const FCase& Case : Cases)
    {
        const TArray<FJJReviewCheckResult> Rows = RomFlagged(R14Held(Case.Bones, Case.Standard));
        const bool bOk = Case.Level
            ? Rows.Num() == 1 && Rows[0].Status == Case.Level && Rows[0].Threshold == Case.Slack
            : Rows.IsEmpty();
        TestTrue(FString::Printf(TEXT("%s: %s"), Case.Label, *RomRows(Rows)), bOk);
    }

    // Extra slack moves both boundaries; severity names the failure level.
    FJJReviewProfileSettings Profile = RomOnly({ TEXT("joint_range") });
    Profile.Checks[TEXT("joint_range")].Threshold = 5;
    auto With = [&Profile](double Degrees)
    {
        const FRomBones Bones = R14Wrist(Degrees);
        return RomFlagged(JJAnimReviewChecks::Evaluate(RomClip({ Bones, Bones }), Profile, RomContext()));
    };
    TestTrue(TEXT("+24.9 is inside 20+5"), With(19 + 24.9).IsEmpty());
    TArray<FJJReviewCheckResult> Rows = With(19 + 39.9);
    TestTrue(TEXT("+39.9 warns with 25: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("warning") && Rows[0].Threshold == 25);
    Rows = With(19 + 40.1);
    TestTrue(TEXT("+40.1 fails with 40: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("failed") && Rows[0].Threshold == 40
        && FMath::IsNearlyEqual(Rows[0].Measured, 40.1, 0.01));
    Profile.Checks[TEXT("joint_range")].Severity = TEXT("warning");
    Rows = With(19 + 40.1);
    TestTrue(TEXT("Severity warning: ") + RomRows(Rows), Rows.Num() == 1 && Rows[0].Status == TEXT("warning") && Rows[0].Threshold == 40);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14RangesTest, "JJAnimReviewKit.R14.SeparateRanges", R14TestFlags)

bool FJJAnimReviewR14RangesTest::RunTest(const FString& Parameters)
{
    const FRomBones Rest = RomRest();
    // Two runs of the same joint and direction; in the second the held value is the smaller of the neighbours.
    const TArray<FJJReviewCheckResult> Rows = RomFlagged(R14Run(RomClip(
    {
        R14KneeBack(42), R14KneeBack(42), Rest,
        R14KneeBack(62), R14KneeBack(82), R14KneeBack(82), R14KneeBack(62)
    })));
    if (!TestEqual(TEXT("Each run is its own result: ") + RomRows(Rows), Rows.Num(), 2))
    {
        return false;
    }
    TestTrue(TEXT("First run: ") + RomRows(Rows), Rows[0].StartFrame == 0 && Rows[0].EndFrame == 1 && FMath::IsNearlyEqual(Rows[0].Measured, 40.0, 0.01)
        && Rows[0].Message.Contains(TEXT("가장 심한 프레임 0f")));
    TestTrue(TEXT("Second run holds the two large samples: ") + RomRows(Rows), Rows[1].StartFrame == 3 && Rows[1].EndFrame == 6
        && FMath::IsNearlyEqual(Rows[1].Measured, 80.0, 0.01) && Rows[1].Message.Contains(TEXT("가장 심한 프레임 4f")));

    const TArray<FJJReviewFinding> Findings = JJAnimReviewFindings::Group(Rows);
    TestEqual(TEXT("Findings stay separate"), Findings.Num(), 2);
    for (const FJJReviewFinding& Finding : Findings)
    {
        TestEqual(TEXT("Axis has no measured value"), Finding.Axis, FString(TEXT("무릎 반대로 꺾임(기준 -2)")));
        TestEqual(TEXT("One range each"), Finding.RangeCount, 1);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14SkipsTest, "JJAnimReviewKit.R14.SkipsAndFilters", R14TestFlags)

bool FJJAnimReviewR14SkipsTest::RunTest(const FString& Parameters)
{
    const FRomBones Bent = R14KneeBack(60);
    const FJJReviewPoseData Pose = RomClip({ Bent, Bent });
    const FJJReviewProfileSettings Profile = RomOnly({ TEXT("joint_range") });
    auto Skipped = [this](const TCHAR* Label, const TArray<FJJReviewCheckResult>& Rows, const TCHAR* Reason)
    {
        TestTrue(FString::Printf(TEXT("%s: %s"), Label, *RomRows(Rows)),
            Rows.Num() == 1 && Rows[0].Status == TEXT("skipped") && Rows[0].Message.Contains(Reason));
    };

    Skipped(TEXT("No standard"), JJAnimReviewChecks::Evaluate(Pose, Profile, RomContext(TEXT("none"))), TEXT("No joint standard"));
    FJJReviewProfileSettings Turned = Profile;
    Turned.ForwardYawOffset = 0;
    Skipped(TEXT("Other front"), JJAnimReviewChecks::Evaluate(Pose, Turned, RomContext()), TEXT("ForwardYawOffset"));

    FRomBones Missing = RomRest();
    Missing.Remove(TEXT("hand_r"));
    Missing.Remove(TEXT("spine_05"));
    const TArray<FJJReviewCheckResult> NoBones = JJAnimReviewChecks::Evaluate(Pose, Profile, RomContext(TEXT("female"), Missing));
    Skipped(TEXT("Missing bone named"), NoBones, TEXT("hand_r"));
    Skipped(TEXT("Every missing bone named"), NoBones, TEXT("spine_05"));

    Skipped(TEXT("Reference outside the range"), JJAnimReviewChecks::Evaluate(Pose, Profile, RomContext(TEXT("female"), R14KneeBack(10))),
        TEXT("Reference pose out of range: calf_l"));

    FJJReviewProfileSettings Ignore = Profile;
    Ignore.IgnoredBones = { TEXT("calf_*") };
    TestTrue(TEXT("IgnoredBones drops the finding"), RomFlagged(JJAnimReviewChecks::Evaluate(Pose, Ignore, RomContext())).IsEmpty());

    FJJReviewCheckContext Skip = RomContext();
    FJJReviewSkippedCheck& Entry = Skip.SkipChecks.AddDefaulted_GetRef();
    Entry.Check = TEXT("joint_range");
    Entry.Reason = TEXT("intended");
    Skipped(TEXT("-Skip"), JJAnimReviewChecks::Evaluate(Pose, Profile, Skip), TEXT("intended"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14FindingsTest, "JJAnimReviewKit.R14.SourceAndPreviousComparison", R14TestFlags)

bool FJJAnimReviewR14FindingsTest::RunTest(const FString& Parameters)
{
    using namespace JJAnimReviewFindings;
    auto Knee = [](double Excess)
    {
        const FRomBones Bones = R14KneeBack(2 + Excess);
        return Group(RomFlagged(R14Held(Bones)));
    };
    auto Status = [](const TArray<FJJReviewFinding>& Findings)
    {
        return CheckStatus(Findings, {});
    };

    TArray<FJJReviewFinding> Current = Knee(40);
    Compare(Current, Knee(40), nullptr, nullptr, TEXT("take_1"));
    TestTrue(TEXT("Same as the source is folded"), Current.Num() == 1 && Current[0].bInSource && Status(Current) == TEXT("passed"));
    Current = Knee(42);
    Compare(Current, Knee(40), nullptr, nullptr, TEXT("take_1"));
    TestTrue(TEXT("Within ten percent of the source is folded"), Current.Num() == 1 && Current[0].bInSource);
    Current = Knee(45);
    Compare(Current, Knee(30), nullptr, nullptr, TEXT("take_1"));
    TestTrue(TEXT("Worse than the source fails"), Current.Num() == 1 && !Current[0].bInSource && Status(Current) == TEXT("failed"));

    FJJReviewBundle Previous = R14Bundle();
    auto Against = [&Previous](TArray<FJJReviewFinding> Now, const TArray<FJJReviewFinding>& Before)
    {
        Previous.Findings = Before;
        for (FJJReviewFinding& Finding : Previous.Findings)
        {
            Finding.FirstSeenTake = TEXT("take_1");
        }
        Compare(Now, {}, &Previous.Findings, &Previous, TEXT("take_2"));
        TArray<FString> Lines;
        for (const FJJReviewFinding& Finding : Now)
        {
            Lines.Add(Finding.Bone.ToString() + TEXT(" ") + Finding.State);
        }
        return FString::Join(Lines, TEXT("; "));
    };
    TestEqual(TEXT("New"), Against(Knee(40), {}), FString(TEXT("calf_l new")));
    TestEqual(TEXT("Worse"), Against(Knee(50), Knee(40)), FString(TEXT("calf_l worse")));
    TestEqual(TEXT("Same"), Against(Knee(40), Knee(40)), FString(TEXT("calf_l same")));
    TestEqual(TEXT("Better"), Against(Knee(40), Knee(50)), FString(TEXT("calf_l better")));
    TestEqual(TEXT("Gone"), Against({}, Knee(40)), FString(TEXT("calf_l gone")));
    TArray<FJJReviewFinding> Two = Knee(30);
    Two.Append(Knee(50));
    TestEqual(TEXT("Compared with the strongest previous range"), Against(Knee(50), Two), FString(TEXT("calf_l same")));
    TestEqual(TEXT("Every current range keeps its own row"), Against(Two, Knee(50)), FString(TEXT("calf_l new; calf_l same")));
    TestEqual(TEXT("Unchanged ranges stay the same"), Against(Two, Two), FString(TEXT("calf_l same; calf_l same")));
    TestEqual(TEXT("Vanished ranges are reported once"), Against({}, Two), FString(TEXT("calf_l gone")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14MarkdownTest, "JJAnimReviewKit.R14.MarkdownSettingsAndOrder", R14TestFlags)

bool FJJAnimReviewR14MarkdownTest::RunTest(const FString& Parameters)
{
    FJJReviewBundle Bundle = R14Bundle();
    auto Line = [&Bundle](const TCHAR* Profile, const TCHAR* Clip)
    {
        Bundle.ProfileSettings.JointStandard = Profile;
        Bundle.Clip.JointStandard = Clip;
        TArray<FString> Lines;
        JJAnimReviewModel::MakeMarkdown(Bundle).ParseIntoArrayLines(Lines);
        const FString* Found = Lines.FindByPredicate([](const FString& Item)
        {
            return Item.StartsWith(TEXT("설정:"));
        });
        return Found ? *Found : FString();
    };
    FString Text = Line(TEXT("female"), TEXT("auto"));
    TestTrue(TEXT("Profile standard: ") + Text, Text.EndsWith(TEXT(" / 관절 기준: 여성")));
    Text = Line(TEXT("female"), TEXT("male"));
    TestTrue(TEXT("Clip override: ") + Text, Text.EndsWith(TEXT(" / 관절 기준: 남성(클립 지정)")));
    Text = Line(TEXT("none"), TEXT("machine"));
    TestTrue(TEXT("Machine: ") + Text, Text.EndsWith(TEXT(" / 관절 기준: 기계(클립 지정)")));
    for (const TCHAR* Clip : { TEXT("auto"), TEXT("none") })
    {
        Text = Line(TEXT("none"), Clip);
        TestTrue(TEXT("No label for none: ") + Text, !Text.IsEmpty() && !Text.Contains(TEXT("관절 기준")));
    }
    Text = Line(TEXT("female"), TEXT("none"));
    TestFalse(TEXT("Clip none hides the profile label: ") + Text, Text.Contains(TEXT("관절 기준")));

    for (int32 Index = 0; Index < 30; ++Index)
    {
        FJJReviewCheckResult& Row = Bundle.Checks.AddDefaulted_GetRef();
        Row.Check = TEXT("pop");
        Row.Status = TEXT("warning");
        Row.Bone = FName(*FString::Printf(TEXT("extra_%d"), Index));
        Row.StartFrame = Row.EndFrame = Index;
        Row.Measured = 900 + Index;
        Row.Threshold = 90;
        Row.Unit = TEXT("deg");
    }
    // Failures still come first; inside one severity joint_range is in the leading group.
    Bundle.Checks.Append(RomFlagged(R14Held(R14KneeBack(20))));
    Bundle.Findings = JJAnimReviewFindings::Group(Bundle.Checks);
    const FString Markdown = JJAnimReviewModel::MakeMarkdown(Bundle);
    TestTrue(TEXT("A joint_range warning is not pushed out by pop warnings: ") + Markdown, Markdown.Contains(TEXT("joint_range calf_l 무릎 반대로 꺾임")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14FormatsTest, "JJAnimReviewKit.R14.RecordFormats", R14TestFlags)

bool FJJAnimReviewR14FormatsTest::RunTest(const FString& Parameters)
{
    FJJReviewBundle Bundle = R14Bundle();
    FJJReviewAnnotation& Note = Bundle.Annotations.AddDefaulted_GetRef();
    Note.AnnotationId = TEXT("n");
    Note.EndFrame = 0;
    Note.Text = TEXT("user");
    Note.AuthoredTake = TEXT("take_1");
    Note.AuthoredContentId = Bundle.ContentId;
    FString Error;
    for (const int32 Version : { 2, 3, 4 })
    {
        FJJReviewBundle Loaded;
        const bool bRead = R14Reads(R14Write(R14AsOld(Bundle, Version)), Loaded, Error);
        if (!TestTrue(FString::Printf(TEXT("v%d reads (%s)"), Version, *Error), bRead))
        {
            continue;
        }
        TestTrue(FString::Printf(TEXT("v%d becomes v6 with none/auto/clip v2"), Version), Loaded.SchemaVersion == 6
            && Loaded.ProfileSettings.JointStandard == TEXT("none") && Loaded.Clip.JointStandard == TEXT("auto") && Loaded.Clip.SchemaVersion == 2);

        TSharedPtr<FJsonObject> Mixed = R14AsOld(Bundle, Version);
        Mixed->GetObjectField(TEXT("profileSettings"))->SetStringField(TEXT("jointStandard"), TEXT("female"));
        TestFalse(FString::Printf(TEXT("v%d with a profile jointStandard is refused"), Version), R14Reads(R14Write(Mixed), Loaded, Error));
        if (Version > 2)
        {
            Mixed = R14AsOld(Bundle, Version);
            Mixed->GetObjectField(TEXT("clip"))->SetStringField(TEXT("jointStandard"), TEXT("auto"));
            TestFalse(FString::Printf(TEXT("v%d with a clip jointStandard is refused"), Version), R14Reads(R14Write(Mixed), Loaded, Error));
            Mixed = R14AsOld(Bundle, Version);
            Mixed->GetObjectField(TEXT("clip"))->SetNumberField(TEXT("schemaVersion"), 2);
            TestFalse(FString::Printf(TEXT("v%d with a v2 clip is refused"), Version), R14Reads(R14Write(Mixed), Loaded, Error));
        }
    }

    Bundle.ProfileSettings.JointStandard = TEXT("male");
    Bundle.Clip.JointStandard = TEXT("machine");
    FString Json;
    JJAnimReviewModel::ToJson(Bundle, Json);
    FJJReviewBundle Loaded;
    TestTrue(TEXT("v6 round trip: ") + Error, R14Reads(Json, Loaded, Error) && Loaded.ProfileSettings.JointStandard == TEXT("male")
        && Loaded.Clip.JointStandard == TEXT("machine"));
    FString Again;
    JJAnimReviewModel::ToJson(Loaded, Again);
    TestEqual(TEXT("Round trip is stable"), Again, Json);
    auto Bad = [&](const TCHAR* Label, TFunctionRef<void(FJsonObject&)> Change)
    {
        const TSharedPtr<FJsonObject> Object = R14Parse(Json);
        Change(*Object);
        TestFalse(Label, R14Reads(R14Write(Object), Loaded, Error));
    };
    Bad(TEXT("Profile case"), [](FJsonObject& Object) { Object.GetObjectField(TEXT("profileSettings"))->SetStringField(TEXT("jointStandard"), TEXT("Female")); });
    Bad(TEXT("Profile auto"), [](FJsonObject& Object) { Object.GetObjectField(TEXT("profileSettings"))->SetStringField(TEXT("jointStandard"), TEXT("auto")); });
    Bad(TEXT("Clip unknown"), [](FJsonObject& Object) { Object.GetObjectField(TEXT("clip"))->SetStringField(TEXT("jointStandard"), TEXT("robot")); });
    Bad(TEXT("Missing profile field"), [](FJsonObject& Object) { Object.GetObjectField(TEXT("profileSettings"))->RemoveField(TEXT("jointStandard")); });
    Bad(TEXT("Missing clip field"), [](FJsonObject& Object) { Object.GetObjectField(TEXT("clip"))->RemoveField(TEXT("jointStandard")); });
    Bad(TEXT("Future version"), [](FJsonObject& Object) { Object.SetNumberField(TEXT("schemaVersion"), 7); });

    // clip.json through the store.
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Root = R14Root(Output);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Root, false, true);
    };
    const FString Path = Root / JJAnimReviewModel::AssetDirectoryKey(R14Fake) / TEXT("clip.json");
    const FString V1 = FString::Printf(TEXT("{\"schemaVersion\":1,\"asset\":\"%s\",\"sources\":[],\"loop\":\"oneshot\",\"skipChecks\":[]}"), *R14Fake);
    FJJAnimReviewStore Store;
    if (!TestTrue(TEXT("Store opens"), Store.Open(Output, R14Fake, Error)))
    {
        return false;
    }
    FFileHelper::SaveStringToFile(V1, *Path);
    FJJReviewClipInfo Clip;
    TestTrue(TEXT("v1 clip reads: ") + Error, Store.ReadClip(Clip, Error) && Clip.SchemaVersion == 2 && Clip.JointStandard == TEXT("auto") && Clip.Loop == TEXT("oneshot"));
    TestEqual(TEXT("Reading leaves the v1 file"), R14Text(Path), V1);
    TestTrue(TEXT("Saving writes v2: ") + Error, Store.SaveClip(Clip, Error) && R14Parse(R14Text(Path))->GetNumberField(TEXT("schemaVersion")) == 2
        && R14Parse(R14Text(Path))->GetStringField(TEXT("jointStandard")) == TEXT("auto"));

    const FString V2 = R14Text(Path);
    const TPair<const TCHAR*, FString> Broken[] =
    {
        { TEXT("v1 holding jointStandard"), V1.Replace(TEXT("\"loop\""), TEXT("\"jointStandard\":\"auto\",\"loop\"")) },
        { TEXT("v3"), V2.Replace(TEXT("\"schemaVersion\": 2"), TEXT("\"schemaVersion\": 3")) },
        { TEXT("wrong case"), V2.Replace(TEXT("\"auto\",\r\n\t\"sources\""), TEXT("\"auto\",\r\n\t\"sources\"")).Replace(TEXT("\"jointStandard\": \"auto\""), TEXT("\"jointStandard\": \"Male\"")) },
        { TEXT("v2 without the field"), V1.Replace(TEXT("\"schemaVersion\":1"), TEXT("\"schemaVersion\":2")) }
    };
    for (const auto& Case : Broken)
    {
        FFileHelper::SaveStringToFile(Case.Value, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        TestFalse(FString::Printf(TEXT("%s does not read"), Case.Key), Store.ReadClip(Clip, Error));
        FJJReviewClipInfo Fresh;
        Fresh.Asset = R14Fake;
        TestFalse(FString::Printf(TEXT("%s is not overwritten"), Case.Key), Store.SaveClip(Fresh, Error));
        TestEqual(FString::Printf(TEXT("%s unchanged"), Case.Key), R14Text(Path), Case.Value);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14ProfileTest, "JJAnimReviewKit.R14.ProfileSettings", R14TestFlags)

bool FJJAnimReviewR14ProfileTest::RunTest(const FString& Parameters)
{
    auto Load = [](const FString& Settings, FJJReviewProfileSettings& Out, FString& Error)
    {
        return JJAnimReviewModel::ProfileFromJson(TEXT("{\"schemaVersion\":1,\"skeleton\":\"/Game/S.S\",\"settings\":") + Settings + TEXT("}"),
            TEXT("/Game/S.S"), Out, Error);
    };
    FJJReviewProfileSettings Settings;
    FString Error;
    TestTrue(TEXT("Omitted is none: ") + Error, Load(TEXT("{}"), Settings, Error) && Settings.JointStandard == TEXT("none")
        && Settings.Checks.Contains(TEXT("joint_range")) && Settings.Checks.Contains(TEXT("body_speed")));
    for (const TCHAR* Value : { TEXT("none"), TEXT("female"), TEXT("male"), TEXT("machine") })
    {
        TestTrue(FString(TEXT("Accepted: ")) + Value, Load(FString::Printf(TEXT("{\"jointStandard\":\"%s\"}"), Value), Settings, Error)
            && Settings.JointStandard == Value);
    }
    for (const TCHAR* Value : { TEXT("\"Female\""), TEXT("\"auto\""), TEXT("\"\""), TEXT("\"robot\""), TEXT("3") })
    {
        TestFalse(FString(TEXT("Refused: ")) + Value, Load(FString::Printf(TEXT("{\"jointStandard\":%s}"), Value), Settings, Error));
    }
    TestEqual(TEXT("Estimated settings pick none"), FJJReviewProfileSettings::Estimate({ TEXT("foot_l") }).JointStandard, FString(TEXT("none")));

    // DataAsset settings written before these checks existed, and a wrong value.
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R14Idle, Error));
    if (!TestTrue(TEXT("Clip loads"), Idle.IsValid()))
    {
        return false;
    }
    const FString Name = TEXT("DA_R14_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UPackage* Package = CreatePackage(*(TEXT("/Game/ClaudeTests/") + Name));
    const TStrongObjectPtr<UJJAnimReviewProfile> Asset(NewObject<UJJAnimReviewProfile>(Package, *Name, RF_Public | RF_Standalone | RF_Transient));
    Asset->Skeleton = Idle->GetSkeleton();
    Asset->Settings.Checks.Remove(TEXT("joint_range"));
    Asset->Settings.Checks.Remove(TEXT("body_speed"));
    bool bEstimated = false;
    FJJReviewProfileSettings Resolved;
    TestTrue(TEXT("DataAsset resolves: ") + Error, JJAnimReviewEngineCompat::ResolveProfile(Idle.Get(), Asset->GetPathName(), Resolved, bEstimated, Error));
    for (const TCHAR* Check : { TEXT("joint_range"), TEXT("body_speed") })
    {
        const FJJReviewCheckSettings* Found = Resolved.Checks.Find(Check);
        TestTrue(FString(TEXT("Default filled in memory: ")) + Check, Found && Found->Threshold == 0 && Found->Severity == TEXT("failed"));
    }
    TestFalse(TEXT("The DataAsset itself is untouched"), Asset->Settings.Checks.Contains(TEXT("joint_range")));
    Asset->Settings.JointStandard = TEXT("Female");
    TestFalse(TEXT("A wrong DataAsset value is an error"), JJAnimReviewEngineCompat::ResolveProfile(Idle.Get(), Asset->GetPathName(), Resolved, bEstimated, Error));
    Asset->ClearFlags(RF_Public | RF_Standalone);
    Package->SetDirtyFlag(false);

    // The shipped mannequin profile.
    if (UAnimSequence* Unused = nullptr; const USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, *R14Mannequin))
    {
        const FString File = FPaths::ProjectPluginsDir() / TEXT("JJAnimReviewKit/ReviewProfiles")
            / (JJAnimReviewModel::AssetDirectoryKey(R14Mannequin) + TEXT(".json"));
        TestTrue(TEXT("Shipped profile loads: ") + Error, JJAnimReviewModel::ProfileFromJson(R14Text(File), R14Mannequin, Settings, Error)
            && Settings.JointStandard == TEXT("female"));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14CommandletTest, "JJAnimReviewKit.R14.CommandletAndService", R14TestFlags)

bool FJJAnimReviewR14CommandletTest::RunTest(const FString& Parameters)
{
    AddExpectedError(TEXT("JointStandard"), EAutomationExpectedErrorFlags::Contains, 0);
    const FString Output = TEXT("ClaudeTests_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Root = R14Root(Output);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().DeleteDirectory(*Root, false, true);
    };
    const TStrongObjectPtr<UJJAnimReviewCommandlet> Commandlet(NewObject<UJJAnimReviewCommandlet>());
    auto Run = [&](const FString& Arguments)
    {
        return Commandlet->Main(Arguments + TEXT(" -Output=") + Output);
    };
    const FString IdleClip = Root / JJAnimReviewModel::AssetDirectoryKey(R14Idle) / TEXT("clip.json");
    const FString WalkClip = Root / JJAnimReviewModel::AssetDirectoryKey(R14Walk) / TEXT("clip.json");
    auto Stored = [](const FString& Path)
    {
        const TSharedPtr<FJsonObject> Object = RomReadJson(Path);
        return Object ? Object->GetStringField(TEXT("jointStandard")) : FString(TEXT("(no file)"));
    };

    for (const TCHAR* Wrong : { TEXT("-JointStandard=Female"), TEXT("-JointStandard="), TEXT("-JointStandard=robot"),
        TEXT("-JointStandard=male -JointStandard=female") })
    {
        TestEqual(FString(TEXT("Single clip refused: ")) + Wrong, Run(TEXT("-Asset=") + R14Idle + TEXT(" ") + Wrong), 2);
        TestEqual(FString(TEXT("Batch refused: ")) + Wrong, Run(TEXT("-Assets=") + R14Idle + TEXT(",") + R14Walk + TEXT(" ") + Wrong), 2);
    }
    TestFalse(TEXT("A wrong value writes nothing"), IFileManager::Get().DirectoryExists(*Root));

    TestTrue(TEXT("Batch with a standard runs"), Run(TEXT("-Assets=") + R14Idle + TEXT(",") + R14Walk + TEXT(" -JointStandard=male")) != 2);
    TestEqual(TEXT("First clip saved"), Stored(IdleClip), FString(TEXT("male")));
    TestEqual(TEXT("Second clip saved"), Stored(WalkClip), FString(TEXT("male")));
    TestTrue(TEXT("Omitted runs"), Run(TEXT("-Asset=") + R14Idle) != 2);
    TestEqual(TEXT("Omitted keeps the stored value"), Stored(IdleClip), FString(TEXT("male")));

    // The tutorial skeleton has no mannequin bones: the chosen standard reaches the check, which skips with names.
    const FString Review = R14Text(Root / JJAnimReviewModel::AssetDirectoryKey(R14Idle) / TEXT("take_1/review.json"));
    TestTrue(TEXT("Saved review is v6 and names the missing bones"), Review.Contains(TEXT("Missing required bones: ")) && Review.Contains(TEXT("\"schemaVersion\": 6")));

    for (const TCHAR* Value : { TEXT("none"), TEXT("auto"), TEXT("female"), TEXT("machine") })
    {
        TestTrue(FString(TEXT("Runs with ")) + Value, Run(TEXT("-Asset=") + R14Idle + TEXT(" -Loop=auto -JointStandard=") + Value) != 2);
        TestEqual(FString(TEXT("Overwrites with ")) + Value, Stored(IdleClip), FString(Value));
    }

    FJJAnimReviewRequest Request;
    Request.Asset = R14Idle;
    Request.Output = Output;
    Request.Loop = TEXT("oneshot");
    Request.JointStandard = TEXT("Female");
    const FString Before = R14Text(IdleClip);
    const FJJAnimReviewResponse Refused = JJAnimReviewService::Run(Request);
    TestTrue(TEXT("Service refuses a wrong value: ") + Refused.Error, Refused.ExitCode == 2 && Refused.Error.Contains(TEXT("JointStandard")));
    TestEqual(TEXT("File unchanged"), R14Text(IdleClip), Before);

    FString Error;
    const TStrongObjectPtr<UAnimSequence> Idle(JJAnimReviewEngineCompat::LoadAnimation(R14Idle, Error));
    if (TestTrue(TEXT("Clip loads"), Idle.IsValid()))
    {
        const FString Name = TEXT("AM_R14_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        UPackage* Package = CreatePackage(*(TEXT("/Game/ClaudeTests/") + Name));
        const TStrongObjectPtr<UAnimMontage> Montage(NewObject<UAnimMontage>(Package, *Name, RF_Public | RF_Standalone | RF_Transient));
        Montage->SetSkeleton(Idle->GetSkeleton());
        FJJAnimReviewRequest Refusal;
        Refusal.Asset = Montage->GetPathName();
        Refusal.Output = Output;
        Refusal.JointStandard = TEXT("female");
        const FJJAnimReviewResponse Answer = JJAnimReviewService::Run(Refusal);
        TestTrue(TEXT("Montage refuses the argument: ") + Answer.Error, Answer.ExitCode == 2 && Answer.Error.Contains(TEXT("-JointStandard")));
        TestFalse(TEXT("No montage folder"), IFileManager::Get().DirectoryExists(*(Root / JJAnimReviewModel::AssetDirectoryKey(Montage->GetPathName()))));
        Montage->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
    }
    return true;
}

// -JJReviewRecords=<folder holding COPIES of saved asset folders>: every stored clip.json reads and stays as it was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14ClipCopiesTest, "JJAnimReviewKit.R14.SavedClipCopies", R14TestFlags)

bool FJJAnimReviewR14ClipCopiesTest::RunTest(const FString& Parameters)
{
    FString Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("JJReviewRecords="), Root))
    {
        AddInfo(TEXT("No -JJReviewRecords= folder given; nothing checked."));
        return true;
    }
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("clip.json"), true, false);
    int32 Version1 = 0;
    for (const FString& File : Files)
    {
        const FString Before = R14Text(File);
        const TSharedPtr<FJsonObject> Object = R14Parse(Before);
        const int32 Version = Object ? static_cast<int32>(Object->GetNumberField(TEXT("schemaVersion"))) : 0;
        Version1 += Version == 1 ? 1 : 0;
        FJJReviewClipInfo Clip;
        FString Error;
        TestTrue(FString::Printf(TEXT("Reads: %s %s"), *File, *Error), Object && JJAnimReviewModel::FromJson(Before, Clip, Error)
            && JJAnimReviewModel::ValidateClip(Clip, Object->GetStringField(TEXT("asset")), Error)
            && Clip.SchemaVersion == 2 && (Version != 1 || Clip.JointStandard == TEXT("auto")));
        TestEqual(TEXT("Unchanged: ") + File, R14Text(File), Before);
    }
    AddInfo(FString::Printf(TEXT("CLIPCOPIES %d, v1 %d"), Files.Num(), Version1));
    TestTrue(TEXT("Some clip files were found"), Files.Num() > 0);
    return true;
}

// Real stored poses against rom.py --json. Needs -JJRomGolden=.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJJAnimReviewR14ScriptTest, "JJAnimReviewKit.R14.PlayerClipsMatchRomPy", R14TestFlags)

bool FJJAnimReviewR14ScriptTest::RunTest(const FString& Parameters)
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
    // bone|axis -> clips and ranges flagged by joint_limits, and how many of those clips joint_range also flags on that bone.
    TMap<FString, FIntVector> Limits;

    for (const TCHAR* Standard : R14Standards)
    {
        const TSharedPtr<FJsonObject> Golden = RomReadJson(Folder / FString::Printf(TEXT("rom_%s.json"), Standard));
        if (!TestTrue(FString(TEXT("Script output exists: ")) + Standard, Golden.IsValid()))
        {
            continue;
        }
        const bool bCompareLimits = FString(Standard) == TEXT("female");
        int32 Clips = 0;
        int32 Rows = 0;
        int32 Bad = 0;
        int32 Extra = 0;
        double MaxDifference = 0;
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
                TestEqual(TEXT("The shipped profile is the female one"), Shipped.JointStandard, FString(TEXT("female")));
                TestEqual(TEXT("Mannequin skeleton"), Animation->GetSkeleton()->GetPathName(), R14Mannequin);
            }
            FJJReviewProfileSettings Profile = Shipped;
            Profile.Checks.Reset();
            Profile.Checks.Add(TEXT("joint_range"), Shipped.Checks.FindChecked(TEXT("joint_range")));
            if (bCompareLimits)
            {
                Profile.Checks.Add(TEXT("joint_limits"), Shipped.Checks.FindChecked(TEXT("joint_limits"))).bEnabled = true;
            }
            const FJJReviewCheckContext Context = JJAnimReviewEngineCompat::CheckContext(Animation.Get(), Profile, Standard);
            const TArray<FJJReviewCheckResult> Results = JJAnimReviewChecks::Evaluate(Pose, Profile, Context);
            ++Clips;

            TMap<FString, TPair<double, FString>> Actual;
            TSet<FName> RangeBones;
            for (const FJJReviewCheckResult& Result : Results)
            {
                if (Result.Check != TEXT("joint_range"))
                {
                    continue;
                }
                if (Result.Status == TEXT("skipped"))
                {
                    AddError(FString::Printf(TEXT("%s %s: joint_range skipped: %s"), Standard, *Clip, *Result.Message));
                    ++Bad;
                    continue;
                }
                if (Result.Bone.IsNone())
                {
                    continue;
                }
                RangeBones.Add(Result.Bone);
                const FString Key = Result.Bone.ToString() + TEXT("|") + Result.Message.Left(Result.Message.Find(TEXT(" | ")));
                TPair<double, FString>& Worst = Actual.FindOrAdd(Key, { -1.0, FString() });
                if (Result.Measured > Worst.Key)
                {
                    Worst = { Result.Measured, Result.Status };
                }
                else
                {
                    ++Extra;
                }
            }
            TSet<FString> Seen;
            for (const auto& Value : Expected->GetArrayField(TEXT("rows")))
            {
                const TSharedPtr<FJsonObject> Row = Value->AsObject();
                FString Name = Row->GetStringField(TEXT("name"));
                Name.RemoveFromStart(TEXT("왼쪽 "));
                Name.RemoveFromStart(TEXT("오른쪽 "));
                const FString Key = FString::Printf(TEXT("%s|%s(기준 %d)"), *Row->GetStringField(TEXT("bone")), *Name,
                    static_cast<int32>(Row->GetNumberField(TEXT("limit"))));
                const double Over = Row->GetNumberField(TEXT("over"));
                const FString Level = Row->GetStringField(TEXT("level")) == TEXT("실패") ? TEXT("failed") : TEXT("warning");
                ++Rows;
                Seen.Add(Key);
                const TPair<double, FString>* Found = Actual.Find(Key);
                if (!Found)
                {
                    AddError(FString::Printf(TEXT("%s %s: only the script reports %s %.3f"), Standard, *Clip, *Key, Over));
                    ++Bad;
                    continue;
                }
                const double Difference = FMath::Abs(Found->Key - Over);
                MaxDifference = FMath::Max(MaxDifference, Difference);
                if (Difference > 0.1 || Found->Value != Level)
                {
                    AddError(FString::Printf(TEXT("%s %s %s: script %s %.3f, kit %s %.3f"), Standard, *Clip, *Key, *Level, Over, *Found->Value, Found->Key));
                    ++Bad;
                }
            }
            for (const auto& Found : Actual)
            {
                if (!Seen.Contains(Found.Key))
                {
                    AddError(FString::Printf(TEXT("%s %s: only the kit reports %s %.3f"), Standard, *Clip, *Found.Key, Found.Value.Key));
                    ++Bad;
                }
            }

            if (bCompareLimits)
            {
                TArray<FJJReviewCheckResult> Physics = Results.FilterByPredicate([](const FJJReviewCheckResult& Result)
                {
                    return Result.Check == TEXT("joint_limits");
                });
                for (const FJJReviewFinding& Finding : JJAnimReviewFindings::Group(Physics))
                {
                    FIntVector& Count = Limits.FindOrAdd(Finding.Bone.ToString() + TEXT(",") + Finding.Axis);
                    ++Count.X;
                    Count.Y += Finding.RangeCount;
                    Count.Z += RangeBones.Contains(Finding.Bone) ? 1 : 0;
                }
            }
        }
        AddInfo(FString::Printf(TEXT("ROMSUMMARY %s clips=%d scriptRows=%d mismatches=%d extraKitRanges=%d maxDifferenceDeg=%.5f"),
            Standard, Clips, Rows, Bad, Extra, MaxDifference));
        TestTrue(TEXT("Player clips were compared"), Clips > 0 && Rows > 0);
    }
    Limits.KeySort([](const FString& A, const FString& B)
    {
        return A < B;
    });
    for (const auto& Entry : Limits)
    {
        AddInfo(FString::Printf(TEXT("JLTABLE %s,clips=%d,ranges=%d,clipsAlsoJointRange=%d"), *Entry.Key, Entry.Value.X, Entry.Value.Y, Entry.Value.Z));
    }
    return true;
}

#endif
