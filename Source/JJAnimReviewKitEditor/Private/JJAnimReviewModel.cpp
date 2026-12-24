#include "JJAnimReviewModel.h"
#include "JJAnimReviewComparison.h"
#include "JJAnimReviewWeapons.h"
#include "JJAnimReviewTargets.h"
#include "JJAnimReviewNotes.h"
#include "JJAnimReviewFindings.h"

#include "Misc/SecureHash.h"
#include "Misc/Paths.h"
#include "Internationalization/Regex.h"
#include "UObject/UnrealType.h"

namespace JJAnimReviewModelPrivate
{
    bool UpgradeClipV1(FJsonObject& Clip, FString& Error)
    {
        const TSharedPtr<FJsonValue> Version = Clip.TryGetField(TEXT("schemaVersion"));
        if (!Version || Version->Type != EJson::Number || Version->AsNumber() != 1
            || Clip.HasField(TEXT("jointStandard")))
        {
            Error = TEXT("Invalid v1 clip schema or unexpected jointStandard");
            return false;
        }

        Clip.SetStringField(TEXT("jointStandard"), TEXT("auto"));
        Clip.SetNumberField(TEXT("schemaVersion"), 2);
        return true;
    }

    bool UpgradePoseInstructions(FJsonObject& Note, const FString& Text, FString& Message)
    {
        const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
        if (!Note.TryGetArrayField(TEXT("poseInstructions"), Entries))
        {
            return false;
        }

        FString Tail;
        JJAnimReviewNotes::SplitPoseInstruction(Text, Message, Tail);
        TArray<FString> Lines;
        Tail.ParseIntoArrayLines(Lines);
        const FRegexPattern Pattern(TEXT("^(.+) parent-space delta: move\\(([+-][0-9.]+),([+-][0-9.]+),([+-][0-9.]+)\\)cm; rotate axis\\(([+-][0-9.]+),([+-][0-9.]+),([+-][0-9.]+)\\) ([0-9.]+)deg;$"));
        bool bReadTail = !Entries->IsEmpty() && Lines.Num() == Entries->Num() + 1;
        TArray<FJJReviewVector> Moves;
        TArray<FJJReviewVector> Axes;
        TArray<double> Degrees;

        for (int32 Index = 0; Index < Entries->Num(); ++Index)
        {
            const auto& Entry = (*Entries)[Index];
            if (Entry->Type != EJson::Object)
            {
                return false;
            }
            auto Value = Entry->AsObject();
            FString Bone;
            double OldDegrees = 0.0;
            if (Value->HasField(TEXT("moveCm")) || Value->HasField(TEXT("rotationAxis"))
                || !Value->HasTypedField<EJson::Number>(TEXT("translationCm"))
                || !Value->TryGetStringField(TEXT("bone"), Bone)
                || !Value->TryGetNumberField(TEXT("rotationDegrees"), OldDegrees))
            {
                return false;
            }
            if (bReadTail)
            {
                FRegexMatcher Matcher(Pattern, Lines[Index + 1]);
                if (Matcher.FindNext() && Matcher.GetCaptureGroup(1) == Bone)
                {
                    double Values[7];
                    for (int32 Component = 0; Component < 7; ++Component)
                    {
                        const FString Number = Matcher.GetCaptureGroup(Component + 2);
                        bReadTail &= LexTryParseString(Values[Component], *Number) && FMath::IsFinite(Values[Component]);
                    }
                    if (bReadTail)
                    {
                        Moves.Add({ Values[0], Values[1], Values[2] });
                        Axes.Add({ Values[3], Values[4], Values[5] });
                        Degrees.Add(Values[6]);
                    }
                }
                else
                {
                    bReadTail = false;
                }
            }
        }

        for (int32 Index = 0; Index < Entries->Num(); ++Index)
        {
            auto Value = (*Entries)[Index]->AsObject();
            const FJJReviewVector Move = bReadTail ? Moves[Index] : FJJReviewVector();
            const FJJReviewVector Axis = bReadTail ? Axes[Index] : FJJReviewVector();
            Value->RemoveField(TEXT("translationCm"));
            Value->SetObjectField(TEXT("moveCm"), FJsonObjectConverter::UStructToJsonObject(Move));
            Value->SetObjectField(TEXT("rotationAxis"), FJsonObjectConverter::UStructToJsonObject(Axis));
            if (bReadTail)
            {
                Value->SetNumberField(TEXT("rotationDegrees"), Degrees[Index]);
            }
        }
        if (!bReadTail)
        {
            Message = Text;
        }
        return true;
    }

    bool UpgradeBundleV5(FJsonObject& Object, FString& Error)
    {
        const TArray<TSharedPtr<FJsonValue>>* Annotations = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Differences = nullptr;
        const TSharedPtr<FJsonObject>* Profile = nullptr;
        const TSharedPtr<FJsonObject>* Settings = nullptr;
        if (!Object.TryGetArrayField(TEXT("annotations"), Annotations)
            || !Object.TryGetArrayField(TEXT("takeDifferences"), Differences)
            || !Object.HasTypedField<EJson::Array>(TEXT("poseDifferences"))
            || !Object.TryGetObjectField(TEXT("profileSettings"), Profile)
            || !(*Profile)->TryGetObjectField(TEXT("checks"), Settings))
        {
            Error = TEXT("Invalid v5 bundle fields");
            return false;
        }
        for (const auto& Entry : *Differences)
        {
            if (Entry->Type != EJson::Object || Entry->AsObject()->HasField(TEXT("part"))
                || Entry->AsObject()->HasField(TEXT("frame")) || Entry->AsObject()->HasField(TEXT("moveCm"))
                || Entry->AsObject()->HasField(TEXT("rotationDegrees")))
            {
                Error = TEXT("Invalid v5 take difference or unexpected v6 fields");
                return false;
            }
        }

        for (const auto& Entry : *Annotations)
        {
            if (Entry->Type != EJson::Object)
            {
                Error = TEXT("Invalid v5 annotation");
                return false;
            }
            FJsonObject& Note = *Entry->AsObject();
            FString Author;
            FString Reply;
            FString Direction;
            FString Amount;
            FString Text;
            FString Message;
            double Frame = 0.0;
            double EndFrame = 0.0;
            const TArray<TSharedPtr<FJsonValue>>* Images = nullptr;
            if (Note.HasField(TEXT("replies")) || Note.HasField(TEXT("poseResults"))
                || !Note.TryGetStringField(TEXT("author"), Author)
                || !Note.TryGetStringField(TEXT("reply"), Reply)
                || !Note.TryGetStringField(TEXT("direction"), Direction)
                || !Note.TryGetStringField(TEXT("amount"), Amount)
                || !Note.TryGetStringField(TEXT("text"), Text)
                || !Note.TryGetNumberField(TEXT("frame"), Frame)
                || !Note.TryGetNumberField(TEXT("endFrame"), EndFrame)
                || !Note.TryGetArrayField(TEXT("images"), Images)
                || !Note.HasTypedField<EJson::Boolean>(TEXT("bFromPreviousVersion"))
                || !UpgradePoseInstructions(Note, Text, Message))
            {
                Error = TEXT("Invalid v5 annotation fields or unexpected v6 fields");
                return false;
            }

            TArray<TSharedPtr<FJsonValue>> Replies;
            if (!Reply.IsEmpty() || (Author == TEXT("ai") && !Images->IsEmpty()))
            {
                auto User = MakeShared<FJsonObject>();
                User->SetStringField(TEXT("author"), TEXT(""));
                User->SetStringField(TEXT("take"), TEXT(""));
                User->SetNumberField(TEXT("frame"), -1);
                User->SetNumberField(TEXT("endFrame"), -1);
                User->SetStringField(TEXT("text"), Reply);
                User->SetArrayField(TEXT("images"), *Images);
                Replies.Add(MakeShared<FJsonValueObject>(User));
                Note.SetArrayField(TEXT("images"), {});
            }

            if (!Direction.IsEmpty() || Amount == TEXT("much"))
            {
                FString Detail = Direction.IsEmpty() ? FString() : TEXT("방향 ") + Direction;
                if (!Amount.IsEmpty())
                {
                    Detail += (Detail.IsEmpty() ? TEXT("") : TEXT(", ")) + Amount;
                }
                Message += TEXT(" (") + Detail + TEXT(")");
            }

            Note.SetStringField(TEXT("text"), Message);
            Note.SetNumberField(TEXT("endFrame"), EndFrame == -1 ? Frame : EndFrame);
            Note.SetArrayField(TEXT("replies"), Replies);
            Note.SetArrayField(TEXT("poseResults"), {});
            for (const TCHAR* Field : { TEXT("reply"), TEXT("direction"), TEXT("amount"), TEXT("bFromPreviousVersion") })
            {
                Note.RemoveField(Field);
            }
        }

        Object.SetArrayField(TEXT("takeDifferences"), {});
        Object.RemoveField(TEXT("poseDifferences"));
        (*Profile)->RemoveField(TEXT("socketBonePairs"));
        (*Settings)->RemoveField(TEXT("socket_drift"));
        Object.SetNumberField(TEXT("schemaVersion"), 6);
        return true;
    }

    bool ValidateMessage(const FString& Author, int32 Frame, int32 EndFrame, const TArray<FString>& Images,
        FString& Error)
    {
        const bool bAI = Author.Equals(TEXT("ai"), ESearchCase::CaseSensitive);
        if ((!Author.IsEmpty() && !bAI) || (bAI && !Images.IsEmpty()))
        {
            Error = TEXT("Invalid annotation message author or AI attachment.");
            return false;
        }
        if (!(Frame == -1 && EndFrame == -1) && (Frame < 0 || EndFrame < Frame))
        {
            Error = TEXT("Invalid annotation message frame range.");
            return false;
        }
        for (const FString& Image : Images)
        {
            if (!JJAnimReviewNotes::IsSafeImagePath(Image))
            {
                Error = TEXT("Invalid annotation image path.");
                return false;
            }
        }
        return true;
    }

    bool ValidateJsonValue(const TSharedPtr<FJsonValue>& Value, const FProperty* Property, FString& Error)
    {
        if (!Value.IsValid() || Value->Type == EJson::Null)
        {
            Error = TEXT("Null JSON property: ") + Property->GetName();
            return false;
        }
        if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
        {
            if (Value->Type != EJson::Object)
            {
                Error = TEXT("Expected structured JSON property: ") + Property->GetName();
                return false;
            }
            return JJAnimReviewModel::ValidateJsonShape(Value->AsObject(), Struct->Struct, Error);
        }
        if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
        {
            if (Value->Type != EJson::Array)
            {
                Error = TEXT("Expected JSON array: ") + Property->GetName();
                return false;
            }
            for (const TSharedPtr<FJsonValue>& Entry : Value->AsArray())
            {
                if (!ValidateJsonValue(Entry, Array->Inner, Error))
                {
                    return false;
                }
            }
        }
        if (const FMapProperty* Map = CastField<FMapProperty>(Property))
        {
            if (Value->Type != EJson::Object)
            {
                Error = TEXT("Expected JSON map: ") + Property->GetName();
                return false;
            }
            for (const auto& Entry : Value->AsObject()->Values)
            {
                if (!ValidateJsonValue(Entry.Value, Map->ValueProp, Error))
                {
                    return false;
                }
            }
        }
        if ((CastField<FBoolProperty>(Property) && Value->Type != EJson::Boolean)
            || (CastField<FNumericProperty>(Property) && Value->Type != EJson::Number)
            || ((CastField<FStrProperty>(Property) || CastField<FNameProperty>(Property)) && Value->Type != EJson::String))
        {
            Error = TEXT("Invalid JSON property type: ") + Property->GetName();
            return false;
        }
        return true;
    }

    void HashText(FMD5& Hash, const FString& Text)
    {
        const FTCHARToUTF8 Utf8(*Text);
        const FString Prefix = FString::Printf(TEXT("%d:"), Utf8.Length());
        const FTCHARToUTF8 PrefixUtf8(*Prefix);
        Hash.Update(reinterpret_cast<const uint8*>(PrefixUtf8.Get()), PrefixUtf8.Length());
        Hash.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
    }

    bool HashNumber(FMD5& Hash, double Value, double Precision)
    {
        if (!FMath::IsFinite(Value) || FMath::Abs(Value / Precision) > 9.e18)
        {
            return false;
        }
        const int64 Rounded = FMath::RoundToInt64(Value / Precision);
        HashText(Hash, FString::Printf(TEXT("%lld"), static_cast<long long>(Rounded)));
        return true;
    }

    bool HashTransform(FMD5& Hash, const FJJReviewTransform& Value)
    {
        if (!FMath::IsFinite(Value.RotationDegrees.X) || !FMath::IsFinite(Value.RotationDegrees.Y)
            || !FMath::IsFinite(Value.RotationDegrees.Z))
        {
            return false;
        }
        const FTransform Transform = Value.ToTransform();
        const FQuat Rotation = Transform.GetRotation().GetNormalized();
        const double Components[] =
        {
            Rotation.W, Rotation.X, Rotation.Y, Rotation.Z
        };
        int64 Rounded[4];
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Components); ++Index)
        {
            Rounded[Index] = FMath::RoundToInt64(FMath::Abs(Components[Index]) / 0.000001);
            if (Components[Index] < 0.0)
            {
                Rounded[Index] = -Rounded[Index];
            }
        }
        // Choose sign after rounding, so near-zero W cannot split +/-180 degrees.
        bool bNegative = false;
        for (const int64 Component : Rounded)
        {
            if (Component != 0)
            {
                bNegative = Component < 0;
                break;
            }
        }
        for (const int64 Component : Rounded)
        {
            const int64 Canonical = bNegative ? -Component : Component;
            HashText(Hash, FString::Printf(TEXT("%lld"), static_cast<long long>(Canonical)));
        }
        return HashNumber(Hash, Value.TranslationCm.X, 0.001)
            && HashNumber(Hash, Value.TranslationCm.Y, 0.001)
            && HashNumber(Hash, Value.TranslationCm.Z, 0.001)
            && HashNumber(Hash, Value.Scale.X, 0.000001)
            && HashNumber(Hash, Value.Scale.Y, 0.000001)
            && HashNumber(Hash, Value.Scale.Z, 0.000001);
    }

    FString OneLine(FString Text, int32 Limit = 240)
    {
        Text.ReplaceInline(TEXT("\r"), TEXT(" "));
        Text.ReplaceInline(TEXT("\n"), TEXT(" "));
        return Text.Left(Limit);
    }

    FString CountByCheck(const TMap<FString, int32>& Counts)
    {
        TArray<FString> Keys;
        Counts.GetKeys(Keys);
        Keys.Sort();
        TArray<FString> Parts;
        for (const FString& Key : Keys)
        {
            Parts.Add(FString::Printf(TEXT("%s %d"), *Key, Counts.FindChecked(Key)));
        }
        return FString::Join(Parts, TEXT(", "));
    }

    FString CheckLine(const FJJReviewCheckResult& Check)
    {
        FString Line = FString::Printf(TEXT("- %s %s %s %d–%df %.1f%s / %.1f"),
            *Check.Status, *Check.Check, *Check.Bone.ToString(), Check.StartFrame, Check.EndFrame,
            Check.Measured, *Check.Unit, Check.Threshold);
        if (!Check.Message.IsEmpty())
        {
            Line += TEXT(": ") + OneLine(Check.Message);
        }
        return Line;
    }

    FString FindingLine(const FJJReviewFinding& Finding)
    {
        FString Bone = Finding.Bone.ToString();
        if (!Finding.Axis.IsEmpty())
        {
            Bone += TEXT(" ") + Finding.Axis;
        }
        FString Line = FString::Printf(TEXT("- %s %s %s %d–%df %.1f%s / %.1f"),
            *Finding.Severity, *Finding.Check, *Bone, Finding.PeakStartFrame, Finding.PeakEndFrame,
            Finding.Measured, *Finding.Unit, Finding.Threshold);
        if (Finding.SourceMeasured >= 0 || Finding.PreviousMeasured >= 0 || !Finding.State.IsEmpty())
        {
            const FString Source = Finding.SourceMeasured >= 0
                ? FString::Printf(TEXT("%.1f"), Finding.SourceMeasured) : TEXT("없음");
            const FString Previous = Finding.PreviousMeasured >= 0
                ? FString::Printf(TEXT("%.1f"), Finding.PreviousMeasured) : TEXT("없음");
            if (JJAnimReviewTargets::IsTargetCheck(Finding.Check) || JJAnimReviewWeapons::IsCheck(Finding.Check))
            {
                Line += FString::Printf(TEXT(" (직전 %s)"), *Previous);
            }
            else
            {
                Line += FString::Printf(TEXT(" (원본 %s, 직전 %s)"), *Source, *Previous);
            }
        }
        if (!Finding.State.IsEmpty())
        {
            const TCHAR* State = TEXT("그대로");
            if (Finding.State == TEXT("new"))
            {
                State = TEXT("새로");
            }
            else if (Finding.State == TEXT("worse"))
            {
                State = TEXT("나빠짐");
            }
            else if (Finding.State == TEXT("better"))
            {
                State = TEXT("나아짐");
            }
            Line += FString::Printf(TEXT(" [%s, %s부터]"), State, *Finding.FirstSeenTake);
        }
        return Line;
    }

    FName PopRegion(const FJJReviewFinding& Finding)
    {
        if (Finding.Check != TEXT("pop") && Finding.Check != TEXT("pop_distance"))
        {
            return NAME_None;
        }
        const FName Part = JJAnimReviewComparison::Part(Finding.Bone);
        if (Part == TEXT("머리") || Part == TEXT("몸통"))
        {
            return TEXT("torso");
        }
        if (Part == TEXT("왼손가락") || Part == TEXT("왼팔"))
        {
            return TEXT("arm_l");
        }
        if (Part == TEXT("오른손가락") || Part == TEXT("오른팔"))
        {
            return TEXT("arm_r");
        }
        if (Part == TEXT("왼다리"))
        {
            return TEXT("leg_l");
        }
        if (Part == TEXT("오른다리"))
        {
            return TEXT("leg_r");
        }
        return NAME_None;
    }

    TArray<int32> MarkdownGroupSizes(const TArray<FJJReviewFinding>& Sorted)
    {
        TArray<int32> Sizes;
        Sizes.Init(1, Sorted.Num());
        TArray<FName> Regions;
        Regions.Reserve(Sorted.Num());
        for (const FJJReviewFinding& Finding : Sorted)
        {
            Regions.Add(PopRegion(Finding));
        }
        for (int32 Index = 0; Index < Sorted.Num(); ++Index)
        {
            if (Sizes[Index] == 0 || Regions[Index].IsNone())
            {
                continue;
            }
            const FJJReviewFinding& Peak = Sorted[Index];
            for (int32 Other = Index + 1; Other < Sorted.Num(); ++Other)
            {
                const FJJReviewFinding& Candidate = Sorted[Other];
                if (Sizes[Other] > 0 && Regions[Index] == Regions[Other]
                    && Peak.Check == Candidate.Check && Peak.Unit == Candidate.Unit && Peak.Severity == Candidate.Severity
                    && static_cast<int64>(Peak.PeakStartFrame) <= static_cast<int64>(Candidate.PeakEndFrame) + 1
                    && static_cast<int64>(Candidate.PeakStartFrame) <= static_cast<int64>(Peak.PeakEndFrame) + 1)
                {
                    ++Sizes[Index];
                    Sizes[Other] = 0;
                }
            }
        }
        return Sizes;
    }
}

bool JJAnimReviewModel::ValidateJsonShape(const TSharedPtr<FJsonObject>& Object, const UStruct* Type, FString& Error)
{
    if (!Object.IsValid())
    {
        Error = TEXT("Expected JSON object");
        return false;
    }
    int32 ExpectedFields = 0;
    for (TFieldIterator<FProperty> Property(Type); Property; ++Property)
    {
        ++ExpectedFields;
        const FString Name = FJsonObjectConverter::StandardizeCase(Property->GetName());
        const TSharedPtr<FJsonValue> Value = Object->TryGetField(Name);
        if (!Value.IsValid())
        {
            Error = TEXT("Missing required JSON field: ") + Name;
            return false;
        }
        if (!JJAnimReviewModelPrivate::ValidateJsonValue(Value, *Property, Error))
        {
            return false;
        }
    }
    if (Object->Values.Num() != ExpectedFields)
    {
        Error = TEXT("Unknown JSON fields; refusing a lossy rewrite");
        return false;
    }
    return true;
}

bool JJAnimReviewModel::PrepareJson(const TSharedPtr<FJsonObject>& Object, const UStruct* Type, FString& Error)
{
    const bool bBundle = Type == FJJReviewBundle::StaticStruct();
    const bool bTargets = Type == FJJReviewTargets::StaticStruct();
    const bool bClip = Type == FJJReviewClipInfo::StaticStruct();
    const bool bBrief = Type == FJJReviewBrief::StaticStruct();
    const bool bDrafts = Type == FJJReviewDrafts::StaticStruct();
    const int32 ExpectedVersion = bBundle ? 6 : (bBrief || bDrafts ? 1 : 2);
    const TSharedPtr<FJsonValue> Version = Object->TryGetField(TEXT("schemaVersion"));
    if (!Version || Version->Type != EJson::Number)
    {
        Error = TEXT("Unsupported review schema version");
        return false;
    }
    if (Version->AsNumber() == ExpectedVersion)
    {
        if (bDrafts)
        {
            const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
            if (!Object->TryGetArrayField(TEXT("drafts"), Entries))
            {
                Error = TEXT("Invalid drafts array");
                return false;
            }
            for (const TSharedPtr<FJsonValue>& Entry : *Entries)
            {
                for (const TCHAR* Field : { TEXT("startFrame"), TEXT("endFrame") })
                {
                    double Frame = 0;
                    if (Entry->Type != EJson::Object || !Entry->AsObject()->TryGetNumberField(Field, Frame)
                        || Frame < -1 || Frame > MAX_int32 || Frame != FMath::FloorToDouble(Frame))
                    {
                        Error = TEXT("Invalid draft frame: ") + FString(Field);
                        return false;
                    }
                }
            }
        }
        return true;
    }
    if (bClip && Version->AsNumber() == 1)
    {
        return JJAnimReviewModelPrivate::UpgradeClipV1(*Object, Error);
    }
    if (bTargets && Version->AsNumber() == 1)
    {
        const TArray<TSharedPtr<FJsonValue>>* Boxes = nullptr;
        if (Object->HasField(TEXT("partners")) || Object->HasField(TEXT("distanceRules"))
            || !Object->TryGetArrayField(TEXT("boxes"), Boxes))
        {
            Error = TEXT("Invalid v1 targets fields");
            return false;
        }
        for (const auto& Box : *Boxes)
        {
            const TSharedPtr<FJsonObject>* Anchor = nullptr;
            if (Box->Type != EJson::Object || !Box->AsObject()->TryGetObjectField(TEXT("anchor"), Anchor)
                || (*Anchor)->HasField(TEXT("partner")))
            {
                Error = TEXT("Invalid v1 target anchor");
                return false;
            }
            (*Anchor)->SetStringField(TEXT("partner"), TEXT(""));
        }
        Object->SetArrayField(TEXT("partners"), TArray<TSharedPtr<FJsonValue>>());
        Object->SetArrayField(TEXT("distanceRules"), TArray<TSharedPtr<FJsonValue>>());
        Object->SetNumberField(TEXT("schemaVersion"), 2);
        return true;
    }
    if (bBundle && Version->AsNumber() == 5)
    {
        return JJAnimReviewModelPrivate::UpgradeBundleV5(*Object, Error);
    }
    if (bBundle && Version->AsNumber() == 4)
    {
        const TSharedPtr<FJsonObject>* Profile = nullptr;
        const TSharedPtr<FJsonObject>* Clip = nullptr;
        if (!Object->TryGetObjectField(TEXT("profileSettings"), Profile)
            || (*Profile)->HasField(TEXT("jointStandard"))
            || !Object->TryGetObjectField(TEXT("clip"), Clip))
        {
            Error = TEXT("Invalid v4 bundle fields or unexpected jointStandard");
            return false;
        }
        if (!JJAnimReviewModelPrivate::UpgradeClipV1(**Clip, Error))
        {
            return false;
        }

        (*Profile)->SetStringField(TEXT("jointStandard"), TEXT("none"));
        Object->SetNumberField(TEXT("schemaVersion"), 5);
        return PrepareJson(Object, Type, Error);
    }
    if (bBundle && Version->AsNumber() == 3)
    {
        const TArray<TSharedPtr<FJsonValue>>* Annotations = nullptr;
        if (!Object->TryGetArrayField(TEXT("annotations"), Annotations))
        {
            Error = TEXT("Missing or invalid v3 annotations");
            return false;
        }
        for (const auto& Annotation : *Annotations)
        {
            if (Annotation->Type != EJson::Object || Annotation->AsObject()->HasField(TEXT("author"))
                || Annotation->AsObject()->HasField(TEXT("reply")))
            {
                Error = TEXT("Invalid v3 annotation or unexpected v4 fields");
                return false;
            }
            Annotation->AsObject()->SetStringField(TEXT("author"), TEXT(""));
            Annotation->AsObject()->SetStringField(TEXT("reply"), TEXT(""));
        }
        Object->SetNumberField(TEXT("schemaVersion"), 4);
        return PrepareJson(Object, Type, Error);
    }
    if (!bBundle || Version->AsNumber() != 2)
    {
        Error = TEXT("Unsupported review schema version");
        return false;
    }

    // Only fields introduced by v3 are synthesized. All v2 fields still go through strict validation.
    FString Asset;
    bool bEstimated = false;
    const TSharedPtr<FJsonObject>* Profile = nullptr;
    const TSharedPtr<FJsonObject>* Settings = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Checks = nullptr;
    if (!Object->TryGetStringField(TEXT("asset"), Asset)
        || !Object->TryGetBoolField(TEXT("bEstimatedProfile"), bEstimated)
        || !Object->TryGetObjectField(TEXT("profileSettings"), Profile)
        || !(*Profile)->TryGetObjectField(TEXT("checks"), Settings)
        || !Object->TryGetArrayField(TEXT("checks"), Checks))
    {
        Error = TEXT("Missing or invalid v2 bundle fields");
        return false;
    }
    FJJReviewClipInfo Clip;
    Clip.Asset = Asset;
    if (Object->HasField(TEXT("clip")) || Object->HasField(TEXT("findings"))
        || Object->HasField(TEXT("takeDifferences")) || (*Profile)->HasField(TEXT("ignoredBones"))
        || (*Profile)->HasField(TEXT("bGroundFromClip")))
    {
        Error = TEXT("Unexpected v3 fields in v2 bundle");
        return false;
    }
    const TSharedPtr<FJsonObject> LegacyClip = FJsonObjectConverter::UStructToJsonObject(Clip);
    if (!LegacyClip)
    {
        Error = TEXT("Cannot create v1 clip fields");
        return false;
    }
    LegacyClip->RemoveField(TEXT("jointStandard"));
    LegacyClip->SetNumberField(TEXT("schemaVersion"), 1);
    Object->SetObjectField(TEXT("clip"), LegacyClip);
    Object->SetArrayField(TEXT("findings"), TArray<TSharedPtr<FJsonValue>>());
    (*Profile)->SetArrayField(TEXT("ignoredBones"), TArray<TSharedPtr<FJsonValue>>());
    (*Profile)->SetBoolField(TEXT("bGroundFromClip"), bEstimated);
    for (const auto& Entry : (*Settings)->Values)
    {
        if (Entry.Value->Type == EJson::Object)
        {
            if (Entry.Value->AsObject()->HasField(TEXT("severity")))
            {
                Error = TEXT("Unexpected severity in v2 profile");
                return false;
            }
            Entry.Value->AsObject()->SetStringField(TEXT("severity"),
                bEstimated && Entry.Key == TEXT("joint_limits") ? TEXT("warning") : TEXT("failed"));
        }
    }
    TArray<TSharedPtr<FJsonValue>> Remaining;
    TArray<TSharedPtr<FJsonValue>> Differences;
    for (const TSharedPtr<FJsonValue>& Check : *Checks)
    {
        FString Name;
        if (Check->Type == EJson::Object && Check->AsObject()->TryGetStringField(TEXT("check"), Name)
            && Name == TEXT("take_difference"))
        {
            Differences.Add(Check);
        }
        else
        {
            Remaining.Add(Check);
        }
    }
    Object->SetArrayField(TEXT("checks"), Remaining);
    Object->SetArrayField(TEXT("takeDifferences"), Differences);
    Object->SetNumberField(TEXT("schemaVersion"), 3);
    return PrepareJson(Object, Type, Error);
}

bool JJAnimReviewModel::ProfileFromJson(const FString& Json, const FString& Skeleton,
    FJJReviewProfileSettings& Settings, FString& Error)
{
    TSharedPtr<FJsonObject> Object;
    const TSharedPtr<FJsonObject>* Overrides = nullptr;
    FString FileSkeleton;
    double Version = 0;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) || !Object
        || Object->Values.Num() != 3 || !Object->HasTypedField<EJson::Number>(TEXT("schemaVersion"))
        || !Object->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1
        || !Object->TryGetStringField(TEXT("skeleton"), FileSkeleton) || FileSkeleton != Skeleton
        || !Object->TryGetObjectField(TEXT("settings"), Overrides))
    {
        Error = TEXT("Invalid review profile schema or skeleton mismatch");
        return false;
    }
    // Merge supplied fields into serialized defaults, retaining per-check thresholds.
    const TSharedPtr<FJsonObject> Defaults = FJsonObjectConverter::UStructToJsonObject(FJJReviewProfileSettings());
    if (!Defaults)
    {
        Error = TEXT("Cannot serialize profile defaults");
        return false;
    }
    const TSharedPtr<FJsonObject> DefaultChecks = Defaults->GetObjectField(TEXT("checks"));
    for (const auto& Entry : (*Overrides)->Values)
    {
        if (!Defaults->HasField(Entry.Key))
        {
            Error = TEXT("Unknown profile field: ") + FString(FStringView(Entry.Key));
            return false;
        }
        if (Entry.Key != TEXT("checks"))
        {
            Defaults->SetField(Entry.Key, Entry.Value);
            continue;
        }
        if (Entry.Value->Type != EJson::Object)
        {
            Error = TEXT("Expected checks object");
            return false;
        }
        for (const auto& Check : Entry.Value->AsObject()->Values)
        {
            if (!DefaultChecks->HasField(Check.Key) || Check.Value->Type != EJson::Object)
            {
                Error = TEXT("Invalid profile check: ") + FString(FStringView(Check.Key));
                return false;
            }
            const TSharedPtr<FJsonObject> Target = DefaultChecks->GetObjectField(Check.Key);
            for (const auto& Field : Check.Value->AsObject()->Values)
            {
                Target->SetField(Field.Key, Field.Value);
            }
        }
    }
    FJJReviewProfileSettings Parsed;
    FText Reason;
    if (!ValidateJsonShape(Defaults, FJJReviewProfileSettings::StaticStruct(), Error))
    {
        return false;
    }
    if (!FJsonObjectConverter::JsonObjectToUStruct(Defaults.ToSharedRef(), &Parsed, 0, 0, true, &Reason))
    {
        Error = Reason.ToString();
        return false;
    }
    for (const auto& Entry : Parsed.Checks)
    {
        if (!Entry.Value.Severity.Equals(TEXT("failed"), ESearchCase::CaseSensitive)
            && !Entry.Value.Severity.Equals(TEXT("warning"), ESearchCase::CaseSensitive))
        {
            Error = TEXT("Invalid severity for ") + Entry.Key.ToString();
            return false;
        }
    }
    if (!IsJointStandard(Parsed.JointStandard))
    {
        Error = TEXT("Invalid profile jointStandard: ") + Parsed.JointStandard;
        return false;
    }
    Settings = MoveTemp(Parsed);
    return true;
}

bool JJAnimReviewModel::IsJointStandard(const FString& Value, bool bAllowAuto)
{
    return Value.Equals(TEXT("none"), ESearchCase::CaseSensitive)
        || Value.Equals(TEXT("female"), ESearchCase::CaseSensitive)
        || Value.Equals(TEXT("male"), ESearchCase::CaseSensitive)
        || Value.Equals(TEXT("machine"), ESearchCase::CaseSensitive)
        || (bAllowAuto && Value.Equals(TEXT("auto"), ESearchCase::CaseSensitive));
}

const FString& JJAnimReviewModel::ResolveJointStandard(const FJJReviewProfileSettings& Profile,
    const FJJReviewClipInfo& Clip)
{
    return Clip.JointStandard == TEXT("auto") ? Profile.JointStandard : Clip.JointStandard;
}

bool JJAnimReviewModel::ValidateClip(const FJJReviewClipInfo& Clip, const FString& Asset, FString& Error)
{
    if (Clip.SchemaVersion != 2 || !Clip.Asset.Equals(Asset, ESearchCase::IgnoreCase)
        || (!Clip.Loop.Equals(TEXT("auto"), ESearchCase::CaseSensitive)
            && !Clip.Loop.Equals(TEXT("loop"), ESearchCase::CaseSensitive)
            && !Clip.Loop.Equals(TEXT("oneshot"), ESearchCase::CaseSensitive)))
    {
        Error = TEXT("Invalid clip schema, asset identity or loop mode");
        return false;
    }
    if (!IsJointStandard(Clip.JointStandard, true))
    {
        Error = TEXT("Invalid clip jointStandard: ") + Clip.JointStandard;
        return false;
    }
    const FJJReviewProfileSettings Defaults;
    for (const FJJReviewSkippedCheck& Skip : Clip.SkipChecks)
    {
        if ((!Defaults.Checks.Contains(FName(*Skip.Check)) && !JJAnimReviewTargets::IsTargetCheck(Skip.Check)
                && !JJAnimReviewWeapons::IsCheck(Skip.Check))
            || Skip.Reason.TrimStartAndEnd().IsEmpty())
        {
            Error = TEXT("Unknown check or missing skip reason: ") + Skip.Check;
            return false;
        }
    }
    return true;
}

bool JJAnimReviewModel::ParseTakeName(const FString& Name, int32& Number)
{
    Number = 0;
    if (!Name.StartsWith(TEXT("take_"), ESearchCase::CaseSensitive) || Name.Len() < 6 || Name[5] == TEXT('0'))
    {
        return false;
    }
    int64 Value = 0;
    for (int32 Index = 5; Index < Name.Len(); ++Index)
    {
        if (Name[Index] < TEXT('0') || Name[Index] > TEXT('9'))
        {
            return false;
        }
        Value = Value * 10 + Name[Index] - TEXT('0');
        if (Value > MAX_int32)
        {
            return false;
        }
    }
    Number = static_cast<int32>(Value);
    return Number > 0;
}

TArray<FString> JJAnimReviewModel::SortTakeNames(const TArray<FString>& Names)
{
    TArray<FString> Result;
    for (const FString& Name : Names)
    {
        int32 Number = 0;
        if (ParseTakeName(Name, Number))
        {
            Result.Add(Name);
        }
    }
    Result.Sort([](const FString& A, const FString& B)
    {
        int32 NumberA = 0;
        int32 NumberB = 0;
        ParseTakeName(A, NumberA);
        ParseTakeName(B, NumberB);
        return NumberA < NumberB;
    });
    return Result;
}

FString JJAnimReviewModel::AssetDirectoryKey(const FString& CanonicalObjectPath)
{
    const FString Lower = CanonicalObjectPath.ToLower();
    FString AssetName;
    CanonicalObjectPath.Split(TEXT("."), nullptr, &AssetName, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
    if (AssetName.IsEmpty())
    {
        CanonicalObjectPath.Split(TEXT("/"), nullptr, &AssetName, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
    }
    FString Readable;
    for (TCHAR Character : AssetName)
    {
        if (FChar::IsAlnum(Character) && Character < 128)
        {
            Readable.AppendChar(Character);
        }
        else
        {
            Readable.AppendChar(TEXT('_'));
        }
    }
    FMD5 Hash;
    const FTCHARToUTF8 Utf8(*Lower);
    Hash.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
    uint8 Digest[16];
    Hash.Final(Digest);
    return Readable.Left(80) + TEXT("_") + BytesToHex(Digest, UE_ARRAY_COUNT(Digest)).ToLower().Left(6);
}

bool JJAnimReviewModel::ComputeContentId(const FJJReviewPoseData& Pose, FString& ContentId, FString& Error)
{
    using namespace JJAnimReviewModelPrivate;
    if (Pose.Samples.IsEmpty() || Pose.BoneNames.IsEmpty()
        || Pose.ParentIndices.Num() != Pose.BoneNames.Num()
        || Pose.RateNumerator <= 0 || Pose.RateDenominator <= 0)
    {
        Error = TEXT("Incomplete pose data");
        return false;
    }
    FMD5 Hash;
    HashText(Hash, TEXT("pose_md5_v2"));
    HashText(Hash, Pose.SamplingPolicy);
    HashText(Hash, FString::FromInt(Pose.RateNumerator));
    HashText(Hash, FString::FromInt(Pose.RateDenominator));
    if (!HashNumber(Hash, Pose.DurationSeconds, 0.000001))
    {
        Error = TEXT("Invalid duration");
        return false;
    }
    for (int32 Index = 0; Index < Pose.BoneNames.Num(); ++Index)
    {
        HashText(Hash, Pose.BoneNames[Index].ToString().ToLower());
        HashText(Hash, FString::FromInt(Pose.ParentIndices[Index]));
    }
    for (const FJJReviewPoseSample& Sample : Pose.Samples)
    {
        HashText(Hash, FString::FromInt(Sample.SourceFrame));
        if (Sample.ComponentTransforms.Num() != Pose.BoneNames.Num()
            || !HashNumber(Hash, Sample.TimeSeconds, 0.000001)
            || !HashTransform(Hash, Sample.RootMotion))
        {
            Error = TEXT("Invalid pose sample shape or numeric data");
            return false;
        }
        for (const FJJReviewTransform& Transform : Sample.ComponentTransforms)
        {
            if (!HashTransform(Hash, Transform))
            {
                Error = TEXT("Invalid transform in pose hash");
                return false;
            }
        }
    }
    HashText(Hash, TEXT("notifies"));
    for (double Time : Pose.NotifyTimesSeconds)
    {
        if (!HashNumber(Hash, Time, 0.000001))
        {
            Error = TEXT("Invalid notify time");
            return false;
        }
    }
    uint8 Digest[16];
    Hash.Final(Digest);
    ContentId = TEXT("pose_md5_v2:") + BytesToHex(Digest, UE_ARRAY_COUNT(Digest)).ToLower();
    return true;
}

bool JJAnimReviewModel::ValidateBundle(const FJJReviewBundle& Bundle, FString& Error)
{
    if (Bundle.SchemaVersion != 6 || Bundle.Asset.IsEmpty() || Bundle.TakeNumber <= 0
        || Bundle.Take != FString::Printf(TEXT("take_%d"), Bundle.TakeNumber)
        || (!Bundle.ContentId.StartsWith(TEXT("pose_md5_v1:"))
            && !Bundle.ContentId.StartsWith(TEXT("pose_md5_v2:"))))
    {
        Error = TEXT("Invalid bundle identity/schema; refusing to overwrite existing data");
        return false;
    }
    if (Bundle.Clip.SchemaVersion != 2 || !IsJointStandard(Bundle.Clip.JointStandard, true)
        || !IsJointStandard(Bundle.ProfileSettings.JointStandard))
    {
        Error = TEXT("Invalid bundle clip schema or jointStandard; refusing to overwrite existing data");
        return false;
    }
    TSet<FString> Ids;
    for (const FJJReviewAnnotation& Annotation : Bundle.Annotations)
    {
        if (Annotation.AnnotationId.IsEmpty() || Ids.Contains(Annotation.AnnotationId)
            || Annotation.AuthoredTake.IsEmpty() || Annotation.AuthoredContentId.IsEmpty()
            || (Annotation.Status != TEXT("open") && Annotation.Status != TEXT("resolved")))
        {
            Error = TEXT("Invalid annotation identity/status");
            return false;
        }
        Ids.Add(Annotation.AnnotationId);
        if (!JJAnimReviewModelPrivate::ValidateMessage(Annotation.Author, Annotation.Frame, Annotation.EndFrame,
            Annotation.Images, Error))
        {
            return false;
        }
        for (const FJJReviewReply& Reply : Annotation.Replies)
        {
            if (Reply.Text.IsEmpty() && Reply.Images.IsEmpty())
            {
                Error = TEXT("An annotation reply requires text or an image.");
                return false;
            }
            if (!JJAnimReviewModelPrivate::ValidateMessage(Reply.Author, Reply.Frame, Reply.EndFrame, Reply.Images, Error))
            {
                return false;
            }
        }
    }
    return true;
}

void JJAnimReviewModel::SelectTake(FJJReviewBundle& NewBundle, const FJJReviewBundle* Latest, const FString& UtcNow)
{
    const bool bSameContent = Latest && Latest->ContentId == NewBundle.ContentId;
    if (Latest && !bSameContent && Latest->TakeNumber == MAX_int32)
    {
        NewBundle.TakeNumber = 0;
        NewBundle.Take.Reset();
        return;
    }
    NewBundle.TakeNumber = Latest ? Latest->TakeNumber + (bSameContent ? 0 : 1) : 1;
    NewBundle.Take = FString::Printf(TEXT("take_%d"), NewBundle.TakeNumber);
    NewBundle.CreatedUtc = bSameContent ? Latest->CreatedUtc : UtcNow;
    NewBundle.UpdatedUtc = UtcNow;
    if (!Latest)
    {
        return;
    }
    if (bSameContent)
    {
        NewBundle.Annotations = Latest->Annotations;
        NewBundle.Images = Latest->Images;
        return;
    }
    for (const FJJReviewAnnotation& Annotation : Latest->Annotations)
    {
        if (Annotation.Status == TEXT("open"))
        {
            NewBundle.Annotations.Add(Annotation);
        }
    }
}

TArray<int32> JJAnimReviewModel::SelectPrunableTakes(const TArray<FJJReviewBundle>& Takes, int32 KeepCount)
{
    TArray<int32> Order;
    for (int32 Index = 0; Index < Takes.Num(); ++Index)
    {
        Order.Add(Index);
    }
    Order.Sort([&Takes](int32 A, int32 B)
    {
        return Takes[A].TakeNumber < Takes[B].TakeNumber;
    });
    TArray<int32> Result;
    if (Order.IsEmpty())
    {
        return Result;
    }
    TSet<FString> ProtectedAuthoredTakes;
    for (const FJJReviewAnnotation& Annotation : Takes[Order.Last()].Annotations)
    {
        if (Annotation.Status == TEXT("open"))
        {
            ProtectedAuthoredTakes.Add(Annotation.AuthoredTake);
        }
    }
    int32 Remaining = Takes.Num();
    for (const int32 Index : Order)
    {
        if (Remaining <= FMath::Max(1, KeepCount) || Index == Order.Last())
        {
            break;
        }
        if (!ProtectedAuthoredTakes.Contains(Takes[Index].Take))
        {
            Result.Add(Index);
            --Remaining;
        }
    }
    return Result;
}

bool JJAnimReviewModel::SetAnnotationState(TArray<FJJReviewBundle>& Takes, const FString& AnnotationId, const FString& Status)
{
    if (Status != TEXT("open") && Status != TEXT("resolved"))
    {
        return false;
    }
    bool bFound = false;
    for (FJJReviewBundle& Take : Takes)
    {
        for (FJJReviewAnnotation& Annotation : Take.Annotations)
        {
            if (Annotation.AnnotationId == AnnotationId)
            {
                Annotation.Status = Status;
                bFound = true;
            }
        }
    }
    return bFound;
}

TOptional<int32> JJAnimReviewModel::LastFrame(double Duration, int32 Numerator, int32 Denominator)
{
    if (!FMath::IsFinite(Duration) || Duration < 0 || Numerator <= 0 || Denominator <= 0)
    {
        return {};
    }
    const double Frames = Duration * Numerator / Denominator;
    if (!FMath::IsFinite(Frames) || Frames > MAX_int32)
    {
        return {};
    }
    return FMath::RoundToInt32(Frames);
}

TOptional<int32> JJAnimReviewModel::LastFrameFromPosePrefix(const FString& Prefix)
{
    const auto ReadNumber = [&Prefix](const TCHAR* Name, double& Value)
    {
        const FString Pattern = FString::Printf(TEXT("\"%s\"\\s*:\\s*(-?[0-9]+(?:\\.[0-9]+)?(?:[eE][+-]?[0-9]+)?)\\s*[,}]"), Name);
        FRegexMatcher Matcher(FRegexPattern(Pattern), Prefix);
        if (!Matcher.FindNext())
        {
            return false;
        }
        Value = FCString::Atod(*Matcher.GetCaptureGroup(1));
        return FMath::IsFinite(Value);
    };
    double Duration = 0;
    double Numerator = 0;
    double Denominator = 0;
    if (!ReadNumber(TEXT("durationSeconds"), Duration) || !ReadNumber(TEXT("rateNumerator"), Numerator)
        || !ReadNumber(TEXT("rateDenominator"), Denominator)
        || Numerator < 1 || Numerator > MAX_int32 || Denominator < 1 || Denominator > MAX_int32
        || FMath::FloorToDouble(Numerator) != Numerator || FMath::FloorToDouble(Denominator) != Denominator)
    {
        return {};
    }
    return LastFrame(Duration, int32(Numerator), int32(Denominator));
}

bool JJAnimReviewModel::ValidateDrafts(const FJJReviewDrafts& Drafts, const FString& Asset, FString& Error)
{
    if (Drafts.SchemaVersion != 1 || Drafts.Asset != Asset)
    {
        Error = TEXT("Invalid draft schema or asset identity");
        return false;
    }

    TSet<FString> Keys;
    for (const FJJReviewDraft& Draft : Drafts.Drafts)
    {
        const bool bNoRange = Draft.StartFrame == INDEX_NONE && Draft.EndFrame == INDEX_NONE;
        const bool bValidRange = Draft.StartFrame >= 0 && Draft.StartFrame <= Draft.EndFrame;
        if (Keys.Contains(Draft.Key) || Draft.Text.IsEmpty() || (!bNoRange && !bValidRange))
        {
            Error = TEXT("Duplicate draft key, empty text or invalid range: ") + Draft.Key;
            return false;
        }
        Keys.Add(Draft.Key);
    }
    return true;
}

bool JJAnimReviewModel::ValidateBrief(const FJJReviewBrief& Brief, const FString& Asset, FString& Error)
{
    if (Brief.SchemaVersion != 1 || Brief.Asset != Asset || Brief.Text.Len() > 800)
    {
        Error = TEXT("클립 방향의 에셋, 버전 또는 글 길이가 올바르지 않습니다 (최대 800자).");
        return false;
    }
    for (const FString& Image : Brief.Images)
    {
        FGuid Id;
        if (!JJAnimReviewNotes::IsSafeImagePath(Image) || !Image.StartsWith(TEXT("notes/brief/"), ESearchCase::CaseSensitive)
            || !FGuid::ParseExact(FPaths::GetBaseFilename(Image), EGuidFormats::Digits, Id))
        {
            Error = TEXT("클립 방향 이미지 경로가 올바르지 않습니다.");
            return false;
        }
    }
    return true;
}

bool JJAnimReviewModel::EqualBrief(const FJJReviewBrief& A, const FJJReviewBrief& B)
{
    FString JsonA;
    FString JsonB;
    return ToJson(A, JsonA) && ToJson(B, JsonB) && JsonA.Equals(JsonB, ESearchCase::CaseSensitive);
}

FString JJAnimReviewModel::MakeMarkdown(const FJJReviewBundle& Bundle, const FString& TargetLine,
    const FJJReviewSummaryContext& Context)
{
    using namespace JJAnimReviewModelPrivate;
    constexpr int32 ByteBudget = 6000;
    constexpr int32 FooterReserve = 240;
    enum ESection
    {
        Failures, Warnings, Notes, Differences, Other, SectionCount
    };
    FString Output;
    FString PendingHeader;
    int32 Omitted[SectionCount] = {};
    ESection Section = Other;
    auto Add = [&](const FString& Line)
    {
        const FString Candidate = Output + PendingHeader + Line + TEXT("\n");
        if (FTCHARToUTF8(*Candidate).Length() > ByteBudget - FooterReserve)
        {
            ++Omitted[Section];
            return false;
        }
        Output = Candidate;
        PendingHeader.Reset();
        return true;
    };

    Add(TEXT("# Animation review ") + OneLine(Bundle.Take, 40));
    if (Bundle.bEstimatedProfile)
    {
        Add(TEXT("WARNING: 추정 프로필 / estimated profile; verify bones and thresholds."));
    }
    Add(OneLine(Bundle.Asset, 160));

    TArray<FString> SourceLabels;
    int32 ComparableSources = 0;
    for (const FString& Source : Bundle.Clip.Sources)
    {
        FString Label = Source;
        const FString SkippedPrefix = TEXT("Source comparison skipped: ") + Source + TEXT(" | ");
        const FString RateWarning = TEXT("Source sampling rate differs; pop depends on frame interval: ") + Source;
        if (Bundle.Warnings.ContainsByPredicate([&](const FString& Warning)
        {
            return Warning.StartsWith(SkippedPrefix);
        }))
        {
            Label += TEXT(" (비교 안 됨)");
        }
        else
        {
            ++ComparableSources;
            if (Bundle.Warnings.Contains(RateWarning))
            {
                Label += TEXT(" (샘플링 속도 다름: pop 주의)");
            }
        }
        SourceLabels.Add(MoveTemp(Label));
    }
    FString SourceSummary = FString::Join(SourceLabels, TEXT(", "));
    if (ComparableSources == 0)
    {
        if (!SourceSummary.IsEmpty())
        {
            SourceSummary += TEXT(" / ");
        }
        SourceSummary += TEXT("없음, 모든 지적 표시");
    }
    FString Profile = Bundle.Profile;
    if (Bundle.bEstimatedProfile)
    {
        Profile = TEXT("추정");
    }
    else if (Profile.IsEmpty())
    {
        Profile = TEXT("기본");
    }
    FString SettingsLine = FString::Printf(TEXT("설정: %s / 원본: %s / Loop: %s"),
        *Profile, *SourceSummary, *Bundle.Clip.Loop);
    const FString& JointStandard = ResolveJointStandard(Bundle.ProfileSettings, Bundle.Clip);
    const TCHAR* JointStandardLabel = nullptr;
    if (JointStandard == TEXT("female"))
    {
        JointStandardLabel = TEXT("여성");
    }
    else if (JointStandard == TEXT("male"))
    {
        JointStandardLabel = TEXT("남성");
    }
    else if (JointStandard == TEXT("machine"))
    {
        JointStandardLabel = TEXT("기계");
    }
    if (JointStandardLabel)
    {
        SettingsLine += FString::Printf(TEXT(" / 관절 기준: %s"), JointStandardLabel);
        if (Bundle.Clip.JointStandard != TEXT("auto"))
        {
            SettingsLine += TEXT("(클립 지정)");
        }
    }
    Add(SettingsLine);
    if (!TargetLine.IsEmpty())
    {
        Add(OneLine(TargetLine, MAX_int32));
    }
    if (Context.bBriefReadFailed)
    {
        Add(TEXT("방향: brief.json을 읽을 수 없음"));
    }
    else
    {
        if (!Context.Brief.Text.IsEmpty())
        {
            Add(TEXT("방향: ") + OneLine(Context.Brief.Text, MAX_int32));
        }
        for (const FString& Image : Context.Brief.Images)
        {
            Add(TEXT("방향 이미지: ") + Image);
        }
    }
    for (const FJJReviewSkippedCheck& Skip : Bundle.Clip.SkipChecks)
    {
        Add(TEXT("- 끈 검사: ") + Skip.Check + TEXT(": ") + OneLine(Skip.Reason, MAX_int32));
    }

    // Migrated v2 reviews retain their recorded raw checks, with no comparison state.
    TArray<FJJReviewFinding> Findings = Bundle.Findings;
    if (Findings.IsEmpty())
    {
        Findings = JJAnimReviewFindings::Group(Bundle.Checks);
    }
    TArray<FJJReviewFinding> Active;
    TArray<FString> Gone;
    TMap<FString, int32> InSourceCounts;
    int32 InSource = 0;
    int32 Failed = 0;
    int32 Warned = 0;
    int32 New = 0;
    int32 Worse = 0;
    int32 Better = 0;
    int32 Same = 0;
    bool bCompared = Findings.IsEmpty() && Bundle.Warnings.ContainsByPredicate([](const FString& Warning)
    {
        return Warning.StartsWith(TEXT("Compared with "));
    });
    for (const FJJReviewFinding& Finding : Findings)
    {
        bCompared |= !Finding.State.IsEmpty();
        if (Finding.State == TEXT("gone"))
        {
            FString Label = Finding.Check + TEXT(" ") + Finding.Bone.ToString() + TEXT(" ") + Finding.Unit;
            if (!Finding.Axis.IsEmpty())
            {
                Label += TEXT(" ") + Finding.Axis;
            }
            Gone.Add(MoveTemp(Label));
            continue;
        }
        if (Finding.bInSource)
        {
            ++InSource;
            ++InSourceCounts.FindOrAdd(Finding.Check);
            continue;
        }
        Active.Add(Finding);
        if (Finding.Severity == TEXT("failed"))
        {
            ++Failed;
            New += Finding.State == TEXT("new") ? 1 : 0;
            Worse += Finding.State == TEXT("worse") ? 1 : 0;
            Better += Finding.State == TEXT("better") ? 1 : 0;
            Same += Finding.State == TEXT("same") ? 1 : 0;
        }
        else if (Finding.Severity == TEXT("warning"))
        {
            ++Warned;
        }
    }

    int32 Passed = 0;
    int32 Skipped = 0;
    TArray<FString> SkippedNames;
    TArray<FJJReviewCheckResult> GeneralFailures;
    TArray<FJJReviewCheckResult> GeneralWarnings;
    for (const FJJReviewCheckResult& Check : Bundle.Checks)
    {
        Passed += Check.Status == TEXT("passed") ? 1 : 0;
        if (Check.Status == TEXT("skipped"))
        {
            ++Skipped;
            SkippedNames.AddUnique(Check.Check);
        }
        if (Check.Bone.IsNone() && Check.Status == TEXT("failed"))
        {
            ++Failed;
            GeneralFailures.Add(Check);
        }
        else if (Check.Bone.IsNone() && Check.Status == TEXT("warning"))
        {
            ++Warned;
            GeneralWarnings.Add(Check);
        }
    }

    FString Summary = FString::Printf(TEXT("결과: 실패 %d"), Failed);
    if (bCompared)
    {
        Summary += FString::Printf(TEXT(" (새로 %d, 나빠짐 %d, 나아짐 %d, 그대로 %d)"), New, Worse, Better, Same);
    }
    else
    {
        Summary += TEXT(" (직전 비교 없음)");
    }
    Summary += FString::Printf(TEXT(" · 경고 %d · 사라짐 %d"), Warned, Gone.Num());
    Add(Summary);
    if (Bundle.CheckStatus == TEXT("not_run"))
    {
        Add(TEXT("검사 없음 (not_run): R0 pose sampling only."));
    }
    FString PassedSummary = FString::Printf(TEXT("통과 합계 / passed: %d"), Passed);
    if (Skipped > 0)
    {
        PassedSummary += FString::Printf(TEXT("; skipped: %d (%s)"), Skipped, *FString::Join(SkippedNames, TEXT(", ")));
    }
    Add(PassedSummary);

    auto AddConversations = [&](const TCHAR* Header, EJJReviewTurn Turn, bool bLastAI)
    {
        Section = Notes;
        PendingHeader = Header;
        for (const FJJReviewAnnotation& Annotation : Bundle.Annotations)
        {
            if (JJAnimReviewNotes::Turn(Annotation) != Turn
                || (Turn == EJJReviewTurn::Done && JJAnimReviewNotes::LastIsAI(Annotation) != bLastAI))
            {
                continue;
            }

            FString Line = TEXT("- ") + JJAnimReviewNotes::Number(Annotation, Bundle.Annotations)
                + TEXT(" ") + JJAnimReviewNotes::AnnotationLine(Annotation, 0);
            const int32 Count = JJAnimReviewNotes::InstructionCount(Annotation);
            if (Count > 1)
            {
                Line += FString::Printf(TEXT(" 지시 %d번째"), Count);
            }
            if (Annotation.AuthoredTake != Bundle.Take)
            {
                Line += TEXT(" ") + JJAnimReviewNotes::AuthoredTakeLabel(Annotation, Bundle.Take, Context.LastFrames);
            }

            auto AddMessage = [&](const FJJReviewReply& Message)
            {
                Line += Message.Author == TEXT("ai") ? TEXT("\n  - AI") : TEXT("\n  - 사용자");
                if (!Message.Take.IsEmpty())
                {
                    Line += TEXT("(") + Message.Take + TEXT(")");
                }
                Line += TEXT(": ") + Message.Text.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\n"), TEXT("\n    "));
                for (const FString& Image : Message.Images)
                {
                    Line += TEXT("\n    image (asset directory): ") + Image;
                }
            };

            const FString Pose = JJAnimReviewNotes::PoseText(Annotation, Bundle.ProfileSettings.ForwardYawOffset);
            if (Turn == EJJReviewTurn::Done)
            {
                AddMessage(JJAnimReviewNotes::LastMessage(Annotation));
            }
            else
            {
                int32 LastAI = INDEX_NONE;
                for (int32 Index = Annotation.Replies.Num() - 1; Index >= 0; --Index)
                {
                    if (Annotation.Replies[Index].Author == TEXT("ai"))
                    {
                        LastAI = Index;
                        break;
                    }
                }
                if (Annotation.Author.IsEmpty() || LastAI == INDEX_NONE)
                {
                    AddMessage(JJAnimReviewNotes::FirstMessage(Annotation));
                    Line += Pose;
                }
                for (int32 Index = 0; Index < Annotation.Replies.Num(); ++Index)
                {
                    if (Annotation.Replies[Index].Author.IsEmpty() || Index == LastAI)
                    {
                        AddMessage(Annotation.Replies[Index]);
                    }
                }
            }
            Add(Line);
        }
        PendingHeader.Reset();
    };
    AddConversations(TEXT("## 사용자 지시 (고칠 것)\n"), EJJReviewTurn::AI, false);

    Active.StableSort([](const FJJReviewFinding& A, const FJJReviewFinding& B)
    {
        if (A.Severity != B.Severity)
        {
            return A.Severity == TEXT("failed");
        }
        if (A.Severity == TEXT("failed"))
        {
            const bool bTargetA = JJAnimReviewTargets::IsTargetCheck(A.Check);
            const bool bTargetB = JJAnimReviewTargets::IsTargetCheck(B.Check);
            if (bTargetA != bTargetB)
            {
                return bTargetA;
            }
        }
        const bool bNewA = A.Check == TEXT("limb_direction") || A.Check == TEXT("limb_flip")
            || A.Check == TEXT("body_overlap") || A.Check == TEXT("joint_range") || A.Check == TEXT("body_speed")
            || A.Check == TEXT("arm_still") || JJAnimReviewWeapons::IsCheck(A.Check);
        const bool bNewB = B.Check == TEXT("limb_direction") || B.Check == TEXT("limb_flip")
            || B.Check == TEXT("body_overlap") || B.Check == TEXT("joint_range") || B.Check == TEXT("body_speed")
            || B.Check == TEXT("arm_still") || JJAnimReviewWeapons::IsCheck(B.Check);
        if (bNewA != bNewB)
        {
            return bNewA;
        }

        return A.Measured / FMath::Max(A.Threshold, 1.e-6) > B.Measured / FMath::Max(B.Threshold, 1.e-6);
    });
    PendingHeader = TEXT("## 고칠 것\n");
    if (GeneralFailures.IsEmpty() && Active.IsEmpty())
    {
        Add(TEXT("- 없음"));
    }
    int32 Shown = 0;
    TMap<FString, int32> Remaining;
    Section = Failures;
    for (const FJJReviewCheckResult& Check : GeneralFailures)
    {
        if (Shown < 20 && Add(CheckLine(Check)))
        {
            ++Shown;
        }
        else
        {
            ++Remaining.FindOrAdd(Check.Check);
            if (Shown >= 20)
            {
                ++Omitted[Section];
            }
        }
    }
    const TArray<int32> GroupSizes = MarkdownGroupSizes(Active);
    for (int32 Index = 0; Index < Active.Num(); ++Index)
    {
        const int32 GroupSize = GroupSizes[Index];
        if (GroupSize == 0)
        {
            continue;
        }
        const FJJReviewFinding& Finding = Active[Index];
        Section = Finding.Severity == TEXT("failed") ? Failures : Warnings;
        FString Line = FindingLine(Finding);
        if (GroupSize > 1)
        {
            Line += FString::Printf(TEXT(" 외 %d개 본"), GroupSize - 1);
        }
        if (Shown < 20 && Add(Line))
        {
            ++Shown;
        }
        else
        {
            Remaining.FindOrAdd(Finding.Check) += GroupSize;
            if (Shown >= 20)
            {
                Omitted[Section] += GroupSize;
            }
            else
            {
                // Add already counted the rejected line once.
                Omitted[Section] += GroupSize - 1;
            }
        }
    }
    if (!Remaining.IsEmpty())
    {
        Section = Other;
        Add(TEXT("- 남은 지적: ") + CountByCheck(Remaining));
    }
    PendingHeader.Reset();

    AddConversations(TEXT("## 답을 기다리는 중 (고치지 않는다)\n"), EJJReviewTurn::User, true);
    AddConversations(TEXT("## 승인됨 (바꾸지 않는다)\n"), EJJReviewTurn::Done, true);
    AddConversations(TEXT("## 끝난 지시 (다시 반영하지 않는다)\n"), EJJReviewTurn::Done, false);
    Section = Other;
    if (InSource > 0)
    {
        Add(FString::Printf(TEXT("원본에도 있음: %d (%s)"), InSource, *CountByCheck(InSourceCounts)));
    }
    if (!Gone.IsEmpty())
    {
        const int32 Extra = FMath::Max(0, Gone.Num() - 10);
        Gone.SetNum(FMath::Min(Gone.Num(), 10));
        FString Line = TEXT("사라짐: ") + FString::Join(Gone, TEXT(", "));
        if (Extra > 0)
        {
            Line += FString::Printf(TEXT(" 외 %d개"), Extra);
            Omitted[Other] += Extra;
        }
        Add(Line);
    }
    Section = Warnings;
    for (const FJJReviewCheckResult& Check : GeneralWarnings)
    {
        Add(CheckLine(Check));
    }
    for (const FString& Warning : Bundle.Warnings)
    {
        if (!Warning.StartsWith(TEXT("Compared with ")) && !Warning.StartsWith(TEXT("Take durations differ")))
        {
            Add(TEXT("- WARNING: ") + OneLine(Warning));
        }
    }
    Section = Other;
    for (const FString& Legend : JJAnimReviewNotes::GroupLegend(Bundle.Annotations))
    {
        Add(TEXT("- group: ") + Legend);
    }
    if (Bundle.Images.Contains(TEXT("sheet.png")))
    {
        Add(TEXT("Sheet: blue=left, red=right, green=center, yellow=annotation; front=mesh +Y (default yaw offset 90)."));
    }
    for (const FString& Image : Bundle.Images)
    {
        Add(TEXT("- image: ") + OneLine(Image, 160));
    }

    PendingHeader = TEXT("## 테이크 차이\n");
    const FString DurationPrefix = TEXT("Take durations differ: ");
    for (const FString& Warning : Bundle.Warnings)
    {
        if (Warning.StartsWith(DurationPrefix))
        {
            Section = Other;
            Add(Warning.Mid(DurationPrefix.Len()));
            break;
        }
    }
    Section = Differences;
    const int32 DifferenceCount = FMath::Min(5, Bundle.TakeDifferences.Num());
    for (int32 Index = 0; Index < DifferenceCount; ++Index)
    {
        const FJJReviewTakeDifference& Difference = Bundle.TakeDifferences[Index];
        const FString Frames = Difference.StartFrame == Difference.EndFrame
            ? FString::Printf(TEXT("%df"), Difference.StartFrame)
            : FString::Printf(TEXT("%d–%df"), Difference.StartFrame, Difference.EndFrame);
        Add(FString::Printf(TEXT("- %s %s 최대 %.1fcm %.0f도 (%s %df)"), *Difference.Part, *Frames,
            Difference.MoveCm, Difference.RotationDegrees, *Difference.Bone.ToString(), Difference.Frame));
    }
    Omitted[Differences] += Bundle.TakeDifferences.Num() - DifferenceCount;

    const int64 TotalOmitted = static_cast<int64>(Omitted[Failures]) + Omitted[Warnings] + Omitted[Notes] + Omitted[Other];
    Output += FString::Printf(
        TEXT("\nOmitted: %lld. failures=%d warnings=%d notes=%d differences=%d other=%d. Full data: review.json; samples: pose.json.\n"),
        static_cast<long long>(TotalOmitted), Omitted[Failures], Omitted[Warnings], Omitted[Notes], Omitted[Differences], Omitted[Other]);
    return Output;
}
