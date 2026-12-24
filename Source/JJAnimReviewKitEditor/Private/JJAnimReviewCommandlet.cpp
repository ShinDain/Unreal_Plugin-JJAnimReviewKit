#include "JJAnimReviewCommandlet.h"

#include "JJAnimReviewEngineCompat.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewService.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogJJAnimReviewCommandlet, Log, All);

namespace JJAnimReviewCommandletPrivate
{
    bool ParseAssets(const FString& Params, TArray<FString>& Assets, FString& Error,
        TOptional<FString>* JointStandard = nullptr)
    {
        const TCHAR* Cursor = *Params;
        FString Token;
        FString List;
        bool bAssets = false;
        bool bConflict = false;
        while (*Cursor)
        {
            if (!FParse::Token(Cursor, Token, false))
            {
                continue;
            }
            if (!Token.StartsWith(TEXT("-")) && !Token.StartsWith(TEXT("/")))
            {
                continue;
            }
            FString Key;
            FString Value;
            if (!Token.Mid(1).Split(TEXT("="), &Key, &Value))
            {
                Key = Token.Mid(1);
            }
            if (Key == TEXT("Assets"))
            {
                if (bAssets)
                {
                    Error = TEXT("Specify -Assets only once");
                    return false;
                }
                List = Value.TrimQuotes();
                bAssets = true;
            }
            else if (Key == TEXT("JointStandard") && JointStandard)
            {
                Value = Value.TrimQuotes();
                if (JointStandard->IsSet() || !JJAnimReviewModel::IsJointStandard(Value, true))
                {
                    Error = TEXT("Specify -JointStandard once as auto, none, female, male or machine");
                    return false;
                }
                *JointStandard = MoveTemp(Value);
            }
            else if (Key == TEXT("Asset") || Key == TEXT("Sources") || Key == TEXT("Loop")
                || Key == TEXT("Skip") || Key == TEXT("Notes") || Key == TEXT("Sheet"))
            {
                bConflict = true;
            }
        }
        if (!bAssets)
        {
            return true;
        }
        if (bConflict)
        {
            Error = TEXT("-Assets cannot be combined with -Asset, -Sources, -Loop, -Skip, -Notes or -Sheet");
            return false;
        }

        List.ParseIntoArray(Assets, TEXT(","), false);
        if (Assets.IsEmpty())
        {
            Error = TEXT("-Assets requires at least one object path");
            return false;
        }
        TSet<FName> Seen;
        for (FString& Asset : Assets)
        {
            Asset.TrimStartAndEndInline();
            if (Asset.IsEmpty())
            {
                Error = TEXT("-Assets contains an empty object path");
                return false;
            }
            FString ObjectPath;
            FString PathError;
            // Recognize aliases of valid paths, but let Run report invalid paths per clip.
            if (!JJAnimReviewEngineCompat::NormalizeAssetPath(Asset, ObjectPath, PathError))
            {
                ObjectPath = Asset;
            }
            const FName Identity(*ObjectPath);
            if (Seen.Contains(Identity))
            {
                Error = TEXT("-Assets contains a duplicate object path: ") + Asset;
                return false;
            }
            Seen.Add(Identity);
        }
        return true;
    }
}

UJJAnimReviewCommandlet::UJJAnimReviewCommandlet()
{
    IsClient = false;
    IsServer = false;
    IsEditor = true;
    LogToConsole = true;
    ShowErrorCount = true;
}

int32 UJJAnimReviewCommandlet::Main(const FString& Params)
{
    TArray<FString> Assets;
    FString Error;
    FJJAnimReviewRequest Request;
    if (!JJAnimReviewCommandletPrivate::ParseAssets(Params, Assets, Error, &Request.JointStandard))
    {
        UE_LOG(LogJJAnimReviewCommandlet, Error, TEXT("%s"), *Error);
        return 2;
    }

    FParse::Value(*Params, TEXT("Asset="), Request.Asset);
    FParse::Value(*Params, TEXT("Profile="), Request.Profile);
    FParse::Value(*Params, TEXT("Output="), Request.Output);
    if (!Assets.IsEmpty())
    {
        int32 MaxExitCode = 0;
        int32 Counts[3] = {};
        for (int32 Index = 0; Index < Assets.Num(); ++Index)
        {
            Request.Asset = Assets[Index];
            const FJJAnimReviewResponse Response = JJAnimReviewService::Run(Request);
            MaxExitCode = FMath::Max(MaxExitCode, Response.ExitCode);
            ++Counts[Response.ExitCode];
            if (Response.ExitCode == 2)
            {
                UE_LOG(LogJJAnimReviewCommandlet, Error, TEXT("%s (exit %d): %s"),
                    *Request.Asset, Response.ExitCode, *Response.Error);
            }
            else
            {
                UE_LOG(LogJJAnimReviewCommandlet, Display, TEXT("%s (exit %d): %s"),
                    *Request.Asset, Response.ExitCode, *Response.TakeDirectory);
            }
            for (const FString& Warning : Response.Warnings)
            {
                UE_LOG(LogJJAnimReviewCommandlet, Warning, TEXT("%s: %s"), *Request.Asset, *Warning);
            }
            if (Index + 1 < Assets.Num())
            {
                JJAnimReviewEngineCompat::CollectBetweenReviews();
            }
        }
        UE_LOG(LogJJAnimReviewCommandlet, Display, TEXT("Reviews: %d total, %d passed, %d failed, %d errors (exit %d)"),
            Assets.Num(), Counts[0], Counts[1], Counts[2], MaxExitCode);
        return MaxExitCode;
    }

    FString Value;
    if (FParse::Value(*Params, TEXT("Sources="), Value, false))
    {
        Request.Sources = Value;
    }
    if (FParse::Value(*Params, TEXT("Loop="), Value, false))
    {
        Request.Loop = Value;
    }
    if (FParse::Value(*Params, TEXT("Skip="), Value, false))
    {
        Request.Skip = Value;
    }
    if (FParse::Value(*Params, TEXT("Notes="), Value, false))
    {
        Request.Notes = Value;
    }
    Request.bCapture = FParse::Param(*Params, TEXT("Sheet"));
    const FJJAnimReviewResponse Response = JJAnimReviewService::Run(Request);
    if (Response.ExitCode == 2)
    {
        UE_LOG(LogJJAnimReviewCommandlet, Error, TEXT("%s"), *Response.Error);
    }
    else
    {
        UE_LOG(LogJJAnimReviewCommandlet, Display, TEXT("Review bundle: %s (exit %d)"), *Response.TakeDirectory, Response.ExitCode);
    }
    for (const FString& Warning : Response.Warnings)
    {
        UE_LOG(LogJJAnimReviewCommandlet, Warning, TEXT("%s"), *Warning);
    }
    return Response.ExitCode;
}
