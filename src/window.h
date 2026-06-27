#ifndef PHONE_AUDIO_WINDOW_H
#define PHONE_AUDIO_WINDOW_H

#include <adwaita.h>

G_DECLARE_FINAL_TYPE (PhoneAudioWindow, phone_audio_window, PHONE_AUDIO, WINDOW, AdwApplicationWindow)

AdwApplicationWindow *phone_audio_window_new (AdwApplication *app);

#endif
