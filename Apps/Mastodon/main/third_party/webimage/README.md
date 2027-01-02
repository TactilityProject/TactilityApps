# webimage

PNG and JPEG decoding with a memory limit.

- Upstream: https://github.com/TactilityProject/TactilityApps, `Apps/WebBrowser/main/Source/core/{Image.h,Image.cpp,stb_image.h}` at revision `8f605ed024009eefbe3c7468028f804c952888c1`
- License: GPL-3.0 (TactilityApps). `stb_image.h` is stb_image v2.30, public domain (http://nothings.org/stb).
- Local modifications: `stbi__expand_png_palette()` in `stb_image.h` rejects a PNG with a palette index past the end of its palette
