#pragma once

#include "JJAnimReviewNotes.h"
#include "Widgets/SCompoundWidget.h"

class SMultiLineEditableTextBox;
class SVerticalBox;

class SJJAnimReviewNoteInput : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SJJAnimReviewNoteInput)
    {
    }
        SLATE_ARGUMENT(FText, HintText)
        SLATE_ARGUMENT(TFunction<void(const FString&)>, Status)
        SLATE_ARGUMENT(TFunction<void()>, Changed)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args);
    FText GetText() const;
    void SetText(const FText& Text);
    const TArray<FJJReviewNewImage>& GetImages() const;
    void ClearImages();

private:
    void PasteImage();
    void AddFiles();
    void RebuildImages();
    TSharedPtr<SMultiLineEditableTextBox> TextBox;
    TSharedPtr<SVerticalBox> ImageRows;
    TArray<FJJReviewNewImage> Images;
    TArray<FString> Labels;
    TFunction<void(const FString&)> Status;
    TFunction<void()> Changed;
    bool bSettingText = false;
};
