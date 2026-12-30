# TactWrite

A word processor for TactilityOS with .docx export.

## Features

- Bold, italic, and left/center/right alignment per paragraph
- Font sizes 16, 20 and 28 pixels
- Page margins, adjustable per side in a dialog
- Add and delete paragraphs; tap a paragraph to edit it in the keyboard editor
- Internal `.tdoc` format with save, open and save-as
- Autosave: the last session resumes on the next start
- Export to `.docx`, which opens in Word and LibreOffice

## Usage

- Toolbar: New, Open, Save (long press: save as), Export `.docx`
- Format row: B, I, L, C, R, A-, A+, Margins, Add, Del
- Tap a paragraph to select it; its text appears in the editor at the bottom

## Layout

- `main/Source/Document.h` - document model
- `main/Source/DocStore.{h,cpp}` - `.tdoc` serialization, atomic save/load
- `main/Source/Docx.h` - dependency-free `.docx` writer (store-only ZIP)
- `main/Source/TactWrite.{h,cpp}` - UI and app logic
- `main/Source/main.cpp` - app entry, event loop, autosave