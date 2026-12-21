#include <miniaudio.h>
#include <cmath>

// Exercise the same engine and mixer as --audio without opening a sound device.
int main() {
    ma_engine_config config = ma_engine_config_init();
    config.noDevice = MA_TRUE;
    config.channels = 2;
    config.sampleRate = 48000;
    ma_engine engine{};
    if (ma_engine_init(&config, &engine) != MA_SUCCESS)
        return 1;
    auto waveConfig = ma_waveform_config_init(ma_format_f32, 2, 48000, ma_waveform_type_sine, .25, 440);
    ma_waveform wave{};
    ma_sound sound{};
    bool heard = false;
    if (ma_waveform_init(&waveConfig, &wave) == MA_SUCCESS) {
        if (ma_sound_init_from_data_source(&engine, &wave, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr,
                                           &sound) == MA_SUCCESS) {
            float samples[1024]{};
            ma_uint64 frames = 0;
            if (ma_sound_start(&sound) == MA_SUCCESS &&
                ma_engine_read_pcm_frames(&engine, samples, 512, &frames) == MA_SUCCESS && frames == 512)
                for (float s : samples)
                    heard |= std::abs(s) > .01f;
            ma_sound_uninit(&sound);
        }
        ma_waveform_uninit(&wave);
    }
    ma_engine_uninit(&engine);
    return heard ? 0 : 1;
}
