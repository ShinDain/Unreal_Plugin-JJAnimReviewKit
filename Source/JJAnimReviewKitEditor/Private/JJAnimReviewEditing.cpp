#include "JJAnimReviewEditing.h"

#include "JJAnimReviewChecks.h"
#include "JJAnimReviewModel.h"
#include "JJAnimReviewNotes.h"

namespace JJAnimReviewEditingPrivate
{
    bool RelativeDelta(const FJJReviewPoseData& Original, const FJJReviewPoseSample& Preview,
        int32 Bone, FVector& Translation, FQuat& Delta)
    {
        FTransform A = Original.Samples[0].ComponentTransforms[Bone].ToTransform();
        FTransform Z = Preview.ComponentTransforms[Bone].ToTransform();
        const int32 Parent = Original.ParentIndices[Bone];
        if (Parent != INDEX_NONE)
        {
            A = A.GetRelativeTransform(Original.Samples[0].ComponentTransforms[Parent].ToTransform());
            Z = Z.GetRelativeTransform(Preview.ComponentTransforms[Parent].ToTransform());
        }
        if (A.ContainsNaN() || Z.ContainsNaN())
        {
            return false;
        }
        Translation = Z.GetTranslation() - A.GetTranslation();
        Delta = (Z.GetRotation() * A.GetRotation().Inverse()).GetNormalized();
        if (Delta.W < 0)
        {
            Delta = Delta * -1.0;
        }
        return true;
    }
}

EJJReviewEditTarget JJAnimReviewEditing::EditTarget(const FJJReviewAnnotation& Note)
{
    if (JJAnimReviewNotes::LastIsAI(Note))
    {
        return EJJReviewEditTarget::Append;
    }
    return Note.Replies.IsEmpty() ? EJJReviewEditTarget::First : EJJReviewEditTarget::Last;
}

FJJReviewReply JJAnimReviewEditing::EditableMessage(const FJJReviewAnnotation& Note)
{
    return EditTarget(Note) == EJJReviewEditTarget::Append ? FJJReviewReply() : JJAnimReviewNotes::LastMessage(Note);
}

bool JJAnimReviewEditing::SameEditTarget(const FJJReviewAnnotation& A, const FJJReviewAnnotation& B)
{
    const FJJReviewReply LastA = JJAnimReviewNotes::LastMessage(A);
    const FJJReviewReply LastB = JJAnimReviewNotes::LastMessage(B);
    return A.AnnotationId == B.AnnotationId && A.Replies.Num() == B.Replies.Num()
        && EditTarget(A) == EditTarget(B) && LastA.Take == LastB.Take
        && LastA.Frame == LastB.Frame && LastA.EndFrame == LastB.EndFrame
        && LastA.Text.Equals(LastB.Text, ESearchCase::CaseSensitive) && LastA.Images == LastB.Images;
}

bool JJAnimReviewEditing::Apply(FJJReviewBundle& Bundle, FJJReviewAnnotation Annotation,
    const FString& Operation, FString& Error)
{
    const int32 Index = Bundle.Annotations.IndexOfByPredicate([&](const FJJReviewAnnotation& Item)
    {
        return Item.AnnotationId == Annotation.AnnotationId;
    });
    if (Operation == TEXT("add"))
    {
        if (Index != INDEX_NONE)
        {
            Error = TEXT("Annotation ID already exists");
            return false;
        }
    }
    else if (Index == INDEX_NONE)
    {
        Error = TEXT("Annotation no longer exists; refresh the tab");
        return false;
    }

    if (Operation == TEXT("delete"))
    {
        Bundle.Annotations.RemoveAt(Index);
        return true;
    }
    if (Operation == TEXT("resolve") || Operation == TEXT("reopen"))
    {
        Bundle.Annotations[Index].Status = Operation == TEXT("resolve") ? TEXT("resolved") : TEXT("open");
        return true;
    }

    FJJReviewBundle Candidate = Bundle;
    if (Operation == TEXT("reply"))
    {
        FJJReviewAnnotation& Existing = Candidate.Annotations[Index];
        const EJJReviewEditTarget Target = EditTarget(Existing);
        if (Target == EJJReviewEditTarget::First)
        {
            Error = TEXT("Use update to edit a user's first message.");
            return false;
        }

        if (Annotation.Text.TrimStartAndEnd().IsEmpty() && Annotation.Images.IsEmpty())
        {
            if (Target == EJJReviewEditTarget::Append)
            {
                Error = TEXT("An annotation reply requires text or an image.");
                return false;
            }
            Existing.Replies.Pop();
        }
        else
        {
            if (Annotation.Text.TrimStartAndEnd().IsEmpty())
            {
                Annotation.Text.Reset();
            }
            FJJReviewReply Reply;
            Reply.Take = Bundle.Take;
            Reply.Frame = Annotation.Frame;
            Reply.EndFrame = Annotation.Frame >= 0 && Annotation.EndFrame == INDEX_NONE
                ? Annotation.Frame : Annotation.EndFrame;
            Reply.Text = MoveTemp(Annotation.Text);
            Reply.Images = MoveTemp(Annotation.Images);

            if (Target == EJJReviewEditTarget::Append)
            {
                Existing.Replies.Add(MoveTemp(Reply));
                Existing.Status = TEXT("open");
            }
            else
            {
                FJJReviewReply& Last = Existing.Replies.Last();
                if (Reply.Frame == INDEX_NONE && Reply.EndFrame == INDEX_NONE)
                {
                    Reply.Frame = Last.Frame;
                    Reply.EndFrame = Last.EndFrame;
                }
                const bool bNewImage = Reply.Images.ContainsByPredicate([&](const FString& Image)
                {
                    return !Last.Images.Contains(Image);
                });
                if (!Last.Text.Equals(Reply.Text, ESearchCase::CaseSensitive) || bNewImage)
                {
                    Existing.Status = TEXT("open");
                }
                Last = MoveTemp(Reply);
            }
        }
    }
    else if (Operation == TEXT("add") || Operation == TEXT("update"))
    {
        if (Annotation.Frame >= 0 && Annotation.EndFrame == INDEX_NONE)
        {
            Annotation.EndFrame = Annotation.Frame;
        }
        if (Operation == TEXT("add"))
        {
            if (Annotation.AnnotationId.IsEmpty())
            {
                Annotation.AnnotationId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
            }
            Annotation.AuthoredTake = Bundle.Take;
            Annotation.AuthoredContentId = Bundle.ContentId;
            Annotation.Status = TEXT("open");
            Candidate.Annotations.Add(MoveTemp(Annotation));
        }
        else
        {
            FJJReviewAnnotation& Existing = Candidate.Annotations[Index];
            if (EditTarget(Existing) != EJJReviewEditTarget::First)
            {
                Error = TEXT("Only the first message of a user annotation without replies can be updated.");
                return false;
            }
            Annotation.AuthoredTake = Bundle.Take;
            Annotation.AuthoredContentId = Bundle.ContentId;
            Annotation.Status = Existing.Status;
            Annotation.Author = Existing.Author;
            Annotation.Replies.Reset();
            Existing = MoveTemp(Annotation);
        }
    }
    else
    {
        Error = TEXT("Unsupported annotation operation");
        return false;
    }

    if (!JJAnimReviewModel::ValidateBundle(Candidate, Error))
    {
        return false;
    }
    Bundle.Annotations = MoveTemp(Candidate.Annotations);
    return true;
}

TArray<FJJReviewPoseDifference> JJAnimReviewEditing::PoseInstructions(const FJJReviewPoseData& Original,
    const FJJReviewPoseSample& Preview,
    double TranslationThreshold, double RotationThreshold, const TSet<FName>* ModifiedBones)
{
    TArray<FJJReviewPoseDifference> Differences;
    if (Original.Samples.Num() != 1 || Original.BoneNames.Num() != Preview.ComponentTransforms.Num()
        || Original.ParentIndices.Num() != Original.BoneNames.Num()
        || Original.Samples[0].ComponentTransforms.Num() != Original.BoneNames.Num())
    {
        return Differences;
    }
    for (int32 B = 0; B < Original.BoneNames.Num(); ++B)
    {
        const int32 Parent = Original.ParentIndices[B];
        if (Parent != INDEX_NONE && !Original.BoneNames.IsValidIndex(Parent))
        {
            return {};
        }
        FVector Translation;
        FQuat Delta;
        if (!JJAnimReviewEditingPrivate::RelativeDelta(Original, Preview, B, Translation, Delta))
        {
            continue;
        }
        const double Degrees = FMath::RadiansToDegrees(Delta.GetAngle());
        if (Translation.Size() <= TranslationThreshold && Degrees <= RotationThreshold)
        {
            continue;
        }
        FJJReviewPoseDifference Difference;
        Difference.Bone = Original.BoneNames[B];
        Difference.Frame = Preview.SourceFrame;
        const FVector Axis = Degrees > UE_SMALL_NUMBER ? Delta.GetRotationAxis() : FVector::ZeroVector;
        Difference.MoveCm = { Translation.X, Translation.Y, Translation.Z };
        Difference.RotationAxis = { Axis.X, Axis.Y, Axis.Z };
        Difference.RotationDegrees = Degrees;
        Differences.Add(Difference);
    }

    if (ModifiedBones)
    {
        Differences = JJAnimReviewNotes::FilterPoseInstructions(Differences, *ModifiedBones);
    }
    return Differences;
}

TArray<FJJReviewPoseResult> JJAnimReviewEditing::PoseResults(const FJJReviewPoseData& Original,
    const FJJReviewPoseSample& Preview)
{
    TArray<FJJReviewPoseResult> Results;
    if (Original.Samples.Num() != 1 || Original.BoneNames.Num() != Preview.ComponentTransforms.Num()
        || Original.Samples[0].ComponentTransforms.Num() != Original.BoneNames.Num())
    {
        return Results;
    }

    const auto& Before = Original.Samples[0].ComponentTransforms;
    const auto& After = Preview.ComponentTransforms;
    auto Location = [](const FJJReviewTransform& Transform)
    {
        return FVector(Transform.TranslationCm.X, Transform.TranslationCm.Y, Transform.TranslationCm.Z);
    };
    for (const auto& Chain : JJAnimReviewChecks::LimbBones)
    {
        const int32 Upper = Original.BoneNames.IndexOfByKey(FName(Chain[0]));
        const int32 Middle = Original.BoneNames.IndexOfByKey(FName(Chain[1]));
        const int32 End = Original.BoneNames.IndexOfByKey(FName(Chain[2]));
        for (int32 Bone : { Middle, End })
        {
            if (Bone == INDEX_NONE)
            {
                continue;
            }
            const FVector Move = Location(After[Bone]) - Location(Before[Bone]);
            FJJReviewPoseResult Result;
            Result.Bone = Original.BoneNames[Bone];
            Result.MoveCm = { Move.X, Move.Y, Move.Z };
            if (Bone == Middle && Upper != INDEX_NONE && End != INDEX_NONE)
            {
                Result.BendBefore = JJAnimReviewChecks::BendDegrees(
                    Location(Before[Middle]) - Location(Before[Upper]), Location(Before[End]) - Location(Before[Middle]));
                Result.BendAfter = JJAnimReviewChecks::BendDegrees(
                    Location(After[Middle]) - Location(After[Upper]), Location(After[End]) - Location(After[Middle]));
            }
            if (Move.Size() > 1.0 || FMath::Abs(Result.BendAfter - Result.BendBefore) > 3.0)
            {
                Results.Add(Result);
            }
        }
    }
    return Results;
}
