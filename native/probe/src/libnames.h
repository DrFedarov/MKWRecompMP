// The mod's own libraries beside the game, which it loads at run time from its folder: voice chat (native/voice) and the
// webcam's capture (native/camera).
#pragma once
#ifdef _WIN32
#define MKWMP_VOICE_LIB "mkwmp-voice.dll"
#define MKWMP_CAMERA_LIB "mkwmp-camera.dll"
#else
#define MKWMP_VOICE_LIB "libmkwmp-voice.so"
#define MKWMP_CAMERA_LIB "libmkwmp-camera.so"
#endif
