#include "JJAnimReviewNoteInput.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Windows/WindowsHWrapper.h"

namespace JJAnimReviewNoteInputCompatPrivate
{
    // A50: the clipboard data is valid only while its global handle is locked.
    bool ReadClipboardImage(FJJReviewNewImage& Image, FString& Label)
    {
        if (!OpenClipboard(nullptr))
        {
            return false;
        }
        ON_SCOPE_EXIT
        {
            CloseClipboard();
        };

        const UINT PngFormat = RegisterClipboardFormatW(L"PNG");
        const bool bDib = !PngFormat || !IsClipboardFormatAvailable(PngFormat);
        HGLOBAL Data = GetClipboardData(bDib ? CF_DIB : PngFormat);
        if (!Data)
        {
            return false;
        }
        const SIZE_T Size = GlobalSize(Data);
        if (Size == 0 || Size > uint64(MAX_int64))
        {
            return false;
        }
        const void* Bytes = GlobalLock(Data);
        if (!Bytes)
        {
            return false;
        }
        ON_SCOPE_EXIT
        {
            GlobalUnlock(Data);
        };

        TArray64<uint8> Bmp;
        if (bDib)
        {
            if (Size < sizeof(BITMAPINFOHEADER) || Size > MAX_uint32 - sizeof(BITMAPFILEHEADER))
            {
                return false;
            }
            BITMAPINFOHEADER Header;
            FMemory::Memcpy(&Header, Bytes, sizeof(Header));
            if (Header.biSize < sizeof(Header) || Header.biSize > Size
                || Header.biWidth <= 0 || Header.biWidth > 8192
                || Header.biHeight == 0 || Header.biHeight < -8192 || Header.biHeight > 8192)
            {
                return false;
            }
            uint64 Colors = Header.biClrUsed;
            if (Colors == 0 && Header.biBitCount <= 8)
            {
                Colors = uint64(1) << Header.biBitCount;
            }
            uint64 PixelOffset = Header.biSize + Colors * sizeof(RGBQUAD);
            if (Header.biSize == sizeof(BITMAPINFOHEADER))
            {
                if (Header.biCompression == BI_BITFIELDS)
                {
                    PixelOffset += 12;
                }
                else if (Header.biCompression == 6) // BI_ALPHABITFIELDS
                {
                    PixelOffset += 16;
                }
            }
            if (PixelOffset >= Size)
            {
                return false;
            }
            BITMAPFILEHEADER FileHeader = {};
            FileHeader.bfType = 0x4d42;
            FileHeader.bfSize = uint32(Size + sizeof(FileHeader));
            FileHeader.bfOffBits = uint32(PixelOffset + sizeof(FileHeader));
            Bmp.Append(reinterpret_cast<const uint8*>(&FileHeader), sizeof(FileHeader));
            Bmp.Append(static_cast<const uint8*>(Bytes), int64(Size));
            Bytes = Bmp.GetData();
        }

        if (!bDib)
        {
            // PNG starts with an 8-byte signature, then the IHDR length/type and dimensions.
            const uint8* Png = static_cast<const uint8*>(Bytes);
            if (Size < 24 || FMemory::Memcmp(Png + 12, "IHDR", 4) != 0)
            {
                return false;
            }
            const auto ReadDimension = [](const uint8* Value)
            {
                return (uint32(Value[0]) << 24) | (uint32(Value[1]) << 16) | (uint32(Value[2]) << 8) | Value[3];
            };
            const uint32 Width = ReadDimension(Png + 16);
            const uint32 Height = ReadDimension(Png + 20);
            if (!Width || !Height || Width > 8192 || Height > 8192)
            {
                return false;
            }
        }

        FImage Decoded;
        if (!FImageUtils::DecompressImage(Bytes, bDib ? Bmp.Num() : int64(Size), Decoded)
            || Decoded.SizeX <= 0 || Decoded.SizeY <= 0 || Decoded.SizeX > 8192 || Decoded.SizeY > 8192)
        {
            return false;
        }
        if (bDib)
        {
            Decoded.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
            for (FColor& Pixel : Decoded.AsBGRA8())
            {
                Pixel.A = 255;
            }
        }
        if (!FImageUtils::CompressImage(Image.Png, TEXT("png"), Decoded))
        {
            return false;
        }
        Label = FString::Printf(TEXT("붙여넣은 이미지 %d×%d"), Decoded.SizeX, Decoded.SizeY);
        return true;
    }
}

void SJJAnimReviewNoteInput::Construct(const FArguments& Args)
{
    Status = Args._Status;
    Changed = Args._Changed;
    ChildSlot
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SBox).MinDesiredHeight(60).MaxDesiredHeight(160)
            [
                SAssignNew(TextBox, SMultiLineEditableTextBox)
                .HintText(Args._HintText)
                .AutoWrapText(true)
                // A64: Slate may notify synchronously during a programmatic SetText.
                .OnTextChanged_Lambda([this](const FText&)
                {
                    if (!bSettingText && Changed)
                    {
                        Changed();
                    }
                })
                .OnKeyDownHandler_Lambda([this](const FGeometry&, const FKeyEvent& Event)
                {
                    if (!Event.IsControlDown() || Event.GetKey() != EKeys::V)
                    {
                        return FReply::Unhandled();
                    }
                    const UINT PngFormat = RegisterClipboardFormatW(L"PNG");
                    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)
                        && ((PngFormat && IsClipboardFormatAvailable(PngFormat)) || IsClipboardFormatAvailable(CF_DIB)))
                    {
                        PasteImage();
                        return FReply::Handled();
                    }
                    return FReply::Unhandled();
                })
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().MaxHeight(100)
        [
            SNew(SScrollBox)
            + SScrollBox::Slot()
            [
                SAssignNew(ImageRows, SVerticalBox)
            ]
        ]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(FText::FromString(TEXT("이미지 붙여넣기"))).OnClicked_Lambda([this]()
                {
                    PasteImage();
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(FText::FromString(TEXT("이미지 파일 추가"))).OnClicked_Lambda([this]()
                {
                    AddFiles();
                    return FReply::Handled();
                })
            ]
        ]
    ];
}

FText SJJAnimReviewNoteInput::GetText() const
{
    return FText::FromString(TextBox->GetText().ToString().Replace(TEXT("\r\n"), TEXT("\n")));
}

void SJJAnimReviewNoteInput::SetText(const FText& Text)
{
    TGuardValue<bool> SettingText(bSettingText, true);
    TextBox->SetText(Text);
}

const TArray<FJJReviewNewImage>& SJJAnimReviewNoteInput::GetImages() const
{
    return Images;
}

void SJJAnimReviewNoteInput::ClearImages()
{
    Images.Reset();
    Labels.Reset();
    RebuildImages();
}

void SJJAnimReviewNoteInput::PasteImage()
{
    FJJReviewNewImage Image;
    FString Label;
    if (!JJAnimReviewNoteInputCompatPrivate::ReadClipboardImage(Image, Label))
    {
        if (Status)
        {
            Status(TEXT("클립보드 이미지를 읽을 수 없거나 크기가 8192픽셀을 넘습니다."));
        }
        return;
    }
    Images.Add(MoveTemp(Image));
    Labels.Add(MoveTemp(Label));
    RebuildImages();
}

void SJJAnimReviewNoteInput::AddFiles()
{
    TArray<FString> Files;
    auto* Desktop = FDesktopPlatformModule::Get();
    if (!Desktop || !Desktop->OpenFileDialog(nullptr, TEXT("주석 이미지"), TEXT(""), TEXT(""),
        TEXT("PNG/JPG|*.png;*.jpg;*.jpeg"), EFileDialogFlags::Multiple, Files))
    {
        return;
    }
    for (const FString& File : Files)
    {
        Images.AddDefaulted_GetRef().SourcePath = File;
        Labels.Add(FPaths::GetCleanFilename(File));
    }
    RebuildImages();
}

void SJJAnimReviewNoteInput::RebuildImages()
{
    ImageRows->ClearChildren();
    for (int32 Index = 0; Index < Images.Num(); ++Index)
    {
        ImageRows->AddSlot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)
            [
                SNew(STextBlock).Text(FText::FromString(TEXT("첨부 예정: ") + Labels[Index])).AutoWrapText(true)
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(FText::FromString(TEXT("빼기"))).OnClicked_Lambda([this, Index]()
                {
                    Images.RemoveAt(Index);
                    Labels.RemoveAt(Index);
                    RebuildImages();
                    return FReply::Handled();
                })
            ]
        ];
    }
}
