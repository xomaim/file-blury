# File Blury

Makes Windows 11 File Explorer see-through with a blurred (Acrylic) background.

## Use
1. Download the **FileBlury** artifact from the latest run in the Actions tab and unzip it.
2. Keep `FileBlury.exe` and `FileBluryHook.dll` in the same folder.
3. Turn on Settings → Personalization → Colors → Dark mode + Transparency effects.
4. Run `FileBlury.exe`, then open File Explorer.

To undo: run `FileBlury.exe --restore` (restarts Explorer). The effect also goes away when you restart or sign out.

## Notes
- Experimental. Works by loading a DLL into explorer.exe, so antivirus may warn about it.
- Code: `src/blurhook.cpp` (the effect) and `src/FileBlury.cpp` (the loader).
