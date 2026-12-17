/** @file
  Dasharo boot front page.

  Shows the most common boot actions and boots the first bootable device when
  the platform timeout expires.

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <Uefi.h>
#include <Pi/PiFirmwareFile.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DxeServicesLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiApplicationEntryPoint.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/SimpleTextIn.h>

#define FRONT_PAGE_TITLE  L"G4DEL Boot Menu"

typedef enum {
  FrontPageBootMenu = 0,
  FrontPageUefiSettings,
  FrontPageUefiShell,
  FrontPageContinue,
  FrontPageItemCount
} DASHARO_FRONT_PAGE_ITEM;

STATIC CONST CHAR16 *mMenuLabels[FrontPageItemCount] = {
  L"Boot Menu",
  L"UEFI Settings",
  L"UEFI Shell",
  L"Continue"
};

STATIC UINTN    mSelectedItem;
STATIC UINT16   mTimeout;
STATIC UINT16   mTimeoutRemain;
STATIC BOOLEAN  mTimerActive;

/**
  Return the current text console dimensions.

  @param[out] Columns  Number of columns.
  @param[out] Rows     Number of rows.
**/
STATIC
VOID
GetConsoleSize (
  OUT UINTN  *Columns,
  OUT UINTN  *Rows
  )
{
  EFI_STATUS  Status;
  UINTN       Cols;
  UINTN       Rws;

  *Columns = 80;
  *Rows    = 25;

  if ((gST->ConOut == NULL) || (gST->ConOut->Mode == NULL)) {
    return;
  }

  Status = gST->ConOut->QueryMode (
                          gST->ConOut,
                          gST->ConOut->Mode->Mode,
                          &Cols,
                          &Rws
                          );
  if (!EFI_ERROR (Status)) {
    *Columns = Cols;
    *Rows    = Rws;
  }
}

/**
  Print a string centered on the given row.

  @param[in] Row        Row to print at.
  @param[in] Text       String to print.
  @param[in] Columns    Console width.
  @param[in] Attribute  Console attribute.
**/
STATIC
VOID
PrintCentered (
  IN UINTN         Row,
  IN CONST CHAR16  *Text,
  IN UINTN         Columns,
  IN UINTN         Attribute
  )
{
  UINTN  Length;
  UINTN  Column;

  Length = StrLen (Text);
  Column = (Length < Columns) ? (Columns - Length) / 2 : 0;

  gST->ConOut->SetAttribute (gST->ConOut, Attribute);
  gST->ConOut->SetCursorPosition (gST->ConOut, Column, Row);
  Print (L"%s", Text);
  gST->ConOut->SetAttribute (gST->ConOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
}

/**
  Draw the front page.
**/
STATIC
VOID
DrawFrontPage (
  VOID
  )
{
  UINTN   Columns;
  UINTN   Rows;
  UINTN   Row;
  UINTN   Index;
  UINTN   Pad;
  UINTN   TextColumn;
  UINTN   Left;
  UINTN   BoxWidth;
  UINTN   MaxLabelLength;
  CHAR16  Buffer[128];

  GetConsoleSize (&Columns, &Rows);

  gST->ConOut->ClearScreen (gST->ConOut);
  gST->ConOut->SetAttribute (gST->ConOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);

  MaxLabelLength = 0;
  for (Index = 0; Index < FrontPageItemCount; Index++) {
    if (StrLen (mMenuLabels[Index]) > MaxLabelLength) {
      MaxLabelLength = StrLen (mMenuLabels[Index]);
    }
  }

  BoxWidth = MaxLabelLength + 8;
  if (BoxWidth > Columns) {
    BoxWidth = Columns;
  }

  Row = (Rows > 14) ? (Rows - 14) / 2 : 0;

  PrintCentered (Row++, FRONT_PAGE_TITLE, Columns, EFI_WHITE | EFI_BACKGROUND_BLACK);
  PrintCentered (Row++, L"----------------------------------------", Columns, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
  Row++;

  for (Index = 0; Index < FrontPageItemCount; Index++) {
    TextColumn = (StrLen (mMenuLabels[Index]) < Columns) ?
                   (Columns - StrLen (mMenuLabels[Index])) / 2 : 0;

    if (Index == mSelectedItem) {
      Left = (BoxWidth < Columns) ? (Columns - BoxWidth) / 2 : 0;

      gST->ConOut->SetAttribute (gST->ConOut, EFI_WHITE | EFI_BACKGROUND_BLUE);
      gST->ConOut->SetCursorPosition (gST->ConOut, Left, Row);
      for (Pad = 0; Pad < BoxWidth; Pad++) {
        Print (L" ");
      }

      gST->ConOut->SetCursorPosition (gST->ConOut, TextColumn, Row);
      Print (L"%s", mMenuLabels[Index]);
      gST->ConOut->SetAttribute (gST->ConOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
    } else {
      gST->ConOut->SetCursorPosition (gST->ConOut, TextColumn, Row);
      Print (L"%s", mMenuLabels[Index]);
    }

    Row++;
  }

  Row++;
  PrintCentered (Row++, L"Up/Down: select   ENTER: confirm", Columns, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
  PrintCentered (Row++, L"F3: Shell   F12: Boot Menu   ESC/F2: UEFI Settings", Columns, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);

  if (mTimerActive) {
    UnicodeSPrint (
      Buffer,
      sizeof (Buffer),
      L"Booting first device in %u second(s)...",
      (UINTN)mTimeoutRemain
      );
  } else {
    UnicodeSPrint (Buffer, sizeof (Buffer), L"Select an option.");
  }

  PrintCentered (Row++, Buffer, Columns, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
}

/**
  Wait for a single key press.
**/
STATIC
VOID
WaitForKeyPress (
  VOID
  )
{
  EFI_INPUT_KEY  Key;
  UINTN          Index;

  gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &Index);
  gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);
}

/**
  Show a message and wait for a key press.

  @param[in] Message  Message to show.
  @param[in] Status   Status to show.
**/
STATIC
VOID
ShowStatusAndWait (
  IN CONST CHAR16  *Message,
  IN EFI_STATUS    Status
  )
{
  gST->ConOut->ClearScreen (gST->ConOut);
  gST->ConOut->SetAttribute (gST->ConOut, EFI_LIGHTGRAY | EFI_BACKGROUND_BLACK);
  Print (L"\n  %s\n\n  Status: %r\n\n  Press any key to return...", Message, Status);
  WaitForKeyPress ();
}

/**
  Load and start an application from a firmware volume.

  @param[in] FileGuid  FFS file GUID.
  @param[in] Name      Human-readable name for error messages.

  @retval EFI_SUCCESS  The application returned.
  @retval Others       The application could not be loaded or started.
**/
STATIC
EFI_STATUS
LaunchFvApp (
  IN CONST EFI_GUID  *FileGuid,
  IN CONST CHAR16    *Name
  )
{
  EFI_STATUS                Status;
  EFI_DEVICE_PATH_PROTOCOL  *DevicePath;
  EFI_HANDLE                ImageHandle;
  CHAR16                    *ExitData;
  UINTN                     ExitDataSize;

  DevicePath = NULL;
  Status     = GetFileDevicePathFromAnyFv (
                 FileGuid,
                 EFI_SECTION_PE32,
                 0,
                 &DevicePath
                 );
  if (EFI_ERROR (Status)) {
    ShowStatusAndWait (Name, Status);
    return Status;
  }

  ImageHandle = NULL;
  Status      = gBS->LoadImage (
                       FALSE,
                       gImageHandle,
                       DevicePath,
                       NULL,
                       0,
                       &ImageHandle
                       );
  FreePool (DevicePath);
  if (EFI_ERROR (Status)) {
    ShowStatusAndWait (Name, Status);
    return Status;
  }

  ExitData     = NULL;
  ExitDataSize = 0;
  gST->ConOut->ClearScreen (gST->ConOut);

  Status = gBS->StartImage (ImageHandle, &ExitDataSize, &ExitData);
  if (ExitData != NULL) {
    FreePool (ExitData);
  }

  gBS->UnloadImage (ImageHandle);

  return Status;
}

/**
  Check whether a boot option points to a firmware volume file.

  @param[in] BootOption  Boot option to check.

  @retval TRUE   The option points to an FV file.
  @retval FALSE  Otherwise.
**/
STATIC
BOOLEAN
IsFvFileBootOption (
  IN EFI_BOOT_MANAGER_LOAD_OPTION  *BootOption
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;

  Node = BootOption->FilePath;
  while (!IsDevicePathEnd (Node)) {
    if ((DevicePathType (Node) == MEDIA_DEVICE_PATH) &&
        (DevicePathSubType (Node) == MEDIA_PIWG_FW_FILE_DP))
    {
      return TRUE;
    }

    Node = NextDevicePathNode (Node);
  }

  return FALSE;
}

/**
  Boot the first bootable device.
**/
STATIC
EFI_STATUS
BootFirstBootOption (
  VOID
  )
{
  EFI_STATUS                     Status;
  EFI_BOOT_MANAGER_LOAD_OPTION   *Options;
  UINTN                          Count;
  UINTN                          Index;
  BOOLEAN                        Found;

  Options = EfiBootManagerGetLoadOptions (&Count, LoadOptionTypeBoot);
  if ((Options == NULL) || (Count == 0)) {
    if (Options != NULL) {
      EfiBootManagerFreeLoadOptions (Options, Count);
    }

    return EFI_NOT_FOUND;
  }

  Found = FALSE;
  for (Index = 0; Index < Count; Index++) {
    if ((Options[Index].Attributes & LOAD_OPTION_ACTIVE) == 0) {
      continue;
    }

    if ((Options[Index].Attributes & LOAD_OPTION_HIDDEN) != 0) {
      continue;
    }

    if ((Options[Index].Attributes & LOAD_OPTION_CATEGORY) == LOAD_OPTION_CATEGORY_APP) {
      continue;
    }

    if (IsFvFileBootOption (&Options[Index])) {
      continue;
    }

    Found = TRUE;
    break;
  }

  if (!Found) {
    EfiBootManagerFreeLoadOptions (Options, Count);
    return EFI_NOT_FOUND;
  }

  gST->ConOut->ClearScreen (gST->ConOut);
  EfiBootManagerBoot (&Options[Index]);
  Status = Options[Index].Status;
  EfiBootManagerFreeLoadOptions (Options, Count);

  return Status;
}

/**
  Run the action selected on the front page.

  @param[in] Item  Selected item.
**/
STATIC
VOID
RunMenuItem (
  IN DASHARO_FRONT_PAGE_ITEM  Item
  )
{
  EFI_STATUS  Status;

  switch (Item) {
    case FrontPageBootMenu:
      Status = LaunchFvApp (
                 (CONST EFI_GUID *)PcdGetPtr (PcdBootDeviceListFile),
                 L"Boot Menu"
                 );
      break;

    case FrontPageUefiSettings:
      Status = LaunchFvApp (
                 (CONST EFI_GUID *)PcdGetPtr (PcdBootManagerMenuFile),
                 L"UEFI Settings"
                 );
      break;

    case FrontPageUefiShell:
      Status = LaunchFvApp (
                 (CONST EFI_GUID *)PcdGetPtr (PcdShellFile),
                 L"UEFI Shell"
                 );
      break;

    case FrontPageContinue:
      Status = BootFirstBootOption ();
      if (EFI_ERROR (Status)) {
        ShowStatusAndWait (
          L"No bootable device was found or the boot attempt failed.",
          Status
          );
      }

      break;

    default:
      Status = EFI_UNSUPPORTED;
      break;
  }

  (VOID)Status;
}

/**
  Reset the front page countdown.
**/
STATIC
VOID
ResetTimeout (
  IN EFI_EVENT  TimerEvent
  )
{
  if (TimerEvent == NULL) {
    return;
  }

  mTimerActive   = TRUE;
  mTimeoutRemain = mTimeout;
  gBS->SetTimer (TimerEvent, TimerPeriodic, EFI_TIMER_PERIOD_SECONDS (1));
}

/**
  Run the front page input loop.

  @retval EFI_SUCCESS  The front page finished normally.
**/
STATIC
EFI_STATUS
RunFrontPage (
  VOID
  )
{
  EFI_STATUS     Status;
  EFI_EVENT      TimerEvent;
  EFI_EVENT      WaitEvents[2];
  UINTN          WaitEventCount;
  UINTN          Index;
  EFI_INPUT_KEY  Key;
  BOOLEAN        Exit;

  TimerEvent = NULL;
  mTimeout   = PcdGet16 (PcdPlatformBootTimeOut);

  if ((mTimeout != 0) && (mTimeout != 0xFFFF)) {
    Status = gBS->CreateEvent (EVT_TIMER, TPL_CALLBACK, NULL, NULL, &TimerEvent);
    if (!EFI_ERROR (Status)) {
      Status = gBS->SetTimer (
                         TimerEvent,
                         TimerPeriodic,
                         EFI_TIMER_PERIOD_SECONDS (1)
                         );
      if (EFI_ERROR (Status)) {
        gBS->CloseEvent (TimerEvent);
        TimerEvent = NULL;
      } else {
        mTimerActive = TRUE;
      }
    }
  }

  mTimeoutRemain = mTimeout;
  mSelectedItem  = 0;
  DrawFrontPage ();

  Exit = FALSE;
  while (!Exit) {
    if (mTimerActive) {
      WaitEventCount = 2;
      WaitEvents[0]  = gST->ConIn->WaitForKey;
      WaitEvents[1]  = TimerEvent;
    } else {
      WaitEventCount = 1;
      WaitEvents[0]  = gST->ConIn->WaitForKey;
    }

    Status = gBS->WaitForEvent (WaitEventCount, WaitEvents, &Index);
    if (EFI_ERROR (Status)) {
      continue;
    }

    if (mTimerActive && (Index == 1)) {
      if (mTimeoutRemain > 0) {
        mTimeoutRemain--;
        DrawFrontPage ();
      }

      if (mTimeoutRemain == 0) {
        gBS->SetTimer (TimerEvent, TimerCancel, 0);
        mTimerActive = FALSE;

        Status = BootFirstBootOption ();
        if (EFI_ERROR (Status)) {
          ShowStatusAndWait (
            L"No bootable device was found or the boot attempt failed.",
            Status
            );
          DrawFrontPage ();
        } else {
          Exit = TRUE;
        }
      }

      continue;
    }

    Status = gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);
    if (EFI_ERROR (Status)) {
      continue;
    }

    ResetTimeout (TimerEvent);

    if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
      RunMenuItem ((DASHARO_FRONT_PAGE_ITEM)mSelectedItem);
      ResetTimeout (TimerEvent);
      DrawFrontPage ();
      continue;
    }

    if (Key.UnicodeChar == 0x1B) {
      RunMenuItem (FrontPageUefiSettings);
      ResetTimeout (TimerEvent);
      DrawFrontPage ();
      continue;
    }

    if (Key.UnicodeChar == CHAR_NULL) {
      if (Key.ScanCode == SCAN_UP) {
        mSelectedItem = (mSelectedItem == 0) ? FrontPageItemCount - 1 : mSelectedItem - 1;
      } else if (Key.ScanCode == SCAN_DOWN) {
        mSelectedItem = (mSelectedItem + 1) % FrontPageItemCount;
      } else if (Key.ScanCode == FixedPcdGet16 (PcdBootMenuKey)) {
        RunMenuItem (FrontPageBootMenu);
        ResetTimeout (TimerEvent);
      } else if (Key.ScanCode == SCAN_F3) {
        RunMenuItem (FrontPageUefiShell);
        ResetTimeout (TimerEvent);
      } else if ((Key.ScanCode == FixedPcdGet16 (PcdSetupMenuKey)) || (Key.ScanCode == SCAN_F2)) {
        RunMenuItem (FrontPageUefiSettings);
        ResetTimeout (TimerEvent);
      }
    }

    DrawFrontPage ();
  }

  if (TimerEvent != NULL) {
    gBS->CloseEvent (TimerEvent);
  }

  return EFI_SUCCESS;
}

/**
  Application entry point.

  @param[in] ImageHandle  Image handle.
  @param[in] SystemTable  System table.

  @retval EFI_SUCCESS  Front page finished.
**/
EFI_STATUS
EFIAPI
DasharoFrontPageEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  return RunFrontPage ();
}
