// Audio decoding and waveform accumulation. Included inside the plugin namespace.
// Streaming 50ms RMS calculated once on the decode thread, then cached.
struct RmsAccumulator {
    size_t bucket = 0;
    double sumSquares = 0.0;
    uint64_t count = 0;
    void Flush(WaveData& wave) {
        if (!count) return;
        if (bucket >= wave.rms.size()) wave.rms.resize(bucket + 1, 0);
        const double amplitude = std::sqrt(sumSquares / static_cast<double>(count));
        wave.rms[bucket] = static_cast<uint16_t>(
            std::min(32767.0, std::max(0.0, amplitude * 32767.0)));
    }
    void Add(WaveData& wave, size_t bin, double normalizedMono) {
        if (count && bin != bucket) {
            Flush(wave);
            sumSquares = 0.0;
            count = 0;
        }
        bucket = bin;
        if (!std::isfinite(normalizedMono)) normalizedMono = 0.0;
        sumSquares += normalizedMono * normalizedMono;
        ++count;
    }
};

// Shared finalization; format-specific decoding and sample conversion remain unchanged.
void FinishDecodedWave(WaveData& wave, const Task& task, RmsAccumulator& rms,
                       harmonic::Probe* probe, uint64_t frames, uint32_t rate) {
    rms.Flush(wave);
    if (!task.index) {
        wave.rms.resize(wave.peaks.size(), 0);
        SetRmsDisplayGain(wave);
    }
    wave.duration_ms = std::max<uint64_t>(1, frames * 1000 / rate);
    wave.harmonicKey = probe ? probe->Estimate() : ReadKeyCache(task);
    if (probe) wave.keyMs = probe->ProcessingMs();
}

// Native FLAC decoding, independent of Windows codecs; background and cache-aware.
std::shared_ptr<WaveData> DecodeFlac(const Task& task, std::wstring& error) {
    drflac* flac = drflac_open_file_w(task.path.c_str(), nullptr);
    if (!flac) { error = L"Impossible d'ouvrir ce fichier FLAC."; return {}; }
    const drflac_uint32 channels = flac->channels, rate = flac->sampleRate;
    if (channels == 0 || channels > 32 || rate == 0) {
        error = L"En-tete FLAC invalide."; drflac_close(flac); return {};
    }
    constexpr drflac_uint64 CHUNK = 4096;
    std::vector<drflac_int16> samples(static_cast<size_t>(CHUNK) * channels);
    auto wave = std::make_shared<WaveData>();
    wavecue::v3::Analysis energy(task.doEnergy,rate);
    std::unique_ptr<harmonic::Probe> harmonicProbe;
    if (task.doKey) harmonicProbe = std::make_unique<harmonic::Probe>(static_cast<int>(rate));
    RmsAccumulator rms;
    const uint64_t bucketFrames = std::max<uint32_t>(1, rate / 20);
    uint64_t frameCount = 0;
    while (TaskCurrent(task)) {
        drflac_uint64 got = drflac_read_pcm_frames_s16(flac, CHUNK, samples.data());
        if (got == 0) break;
        for (drflac_uint64 i = 0; i < got; ++i, ++frameCount) {
            size_t bin = static_cast<size_t>(frameCount / bucketFrames);
            if (bin >= 1000000) { error = L"FLAC trop long pour cette version."; break; }
            if (!task.index && bin >= wave->peaks.size()) wave->peaks.resize(bin + 1, 0);
            int maximum = 0;
            double mixed = 0, left=0, right=0;
            for (drflac_uint32 ch = 0; ch < channels; ++ch) {
                int sample = static_cast<int>(samples[static_cast<size_t>(i) * channels + ch]);
                if(!task.index) maximum = std::max(maximum, sample < 0 ? -sample : sample);
                if(task.doEnergy && ch<2)(ch?right:left)=sample/32768.;
                mixed += static_cast<double>(sample);
            }
            if(!task.index) wave->peaks[bin] = static_cast<uint16_t>(std::max<int>(
                wave->peaks[bin], std::min(maximum, 32767)));
            if(task.doEnergy)energy.add(left,channels==1?left:right);
            if (harmonicProbe) harmonicProbe->Add(static_cast<float>(mixed / (32768.0 * channels)));
            if(!task.index || bin<2500) rms.Add(*wave, bin, mixed / (32768.0 * channels));
        }
        if (!error.empty()) break;
        if (flac->totalPCMFrameCount > 0)
            if (!task.playing && !task.index && !task.batch) g_progress.store(static_cast<int>(std::min<uint64_t>(99, frameCount * 100 / flac->totalPCMFrameCount)));
        Sleep(0);
    }
    drflac_close(flac);
    if (!TaskCurrent(task) || !error.empty()) return {};
    if (frameCount == 0 || (!task.index && wave->peaks.empty())) {
        error = L"FLAC sans echantillons audio."; return {};
    }
    if(task.doEnergy){
        wave->energyScore=energy.finish();
        wave->k1=energy.promote(wave->energyScore);
        wave->variant=energy.variant(wave->energyScore,wave->k1);
        wave->energyDone=true;
    }
    FinishDecodedWave(*wave, task, rms, harmonicProbe.get(), frameCount, rate);
    return wave;
}

// OGG Vorbis waveform analysis uses a streaming decoder. It never allocates
// a full decoded song, and shares the existing ~50ms peak-cache format.
std::shared_ptr<WaveData> DecodeOgg(const Task& task, std::wstring& error) {
    FILE* file = nullptr;
    if (_wfopen_s(&file, task.path.c_str(), L"rb") != 0 || !file) {
        error = L"Impossible d'ouvrir ce fichier OGG."; return {};
    }
    int decoderError = 0;
    stb_vorbis* vorbis = stb_vorbis_open_file(file, 1, &decoderError, nullptr);
    if (!vorbis) {
        // On failure stb_vorbis does not consistently take ownership.
        // Avoid a double fclose: the decoder's documented ownership applies
        // to successfully opened streams.
        fclose(file);
        error = L"OGG Vorbis invalide ou codec OGG non pris en charge.";
        return {};
    }
    stb_vorbis_info info = stb_vorbis_get_info(vorbis);
    const int channels = info.channels, rate = info.sample_rate;
    if (channels < 1 || channels > 32 || rate <= 0) {
        stb_vorbis_close(vorbis);
        error = L"Format audio OGG invalide."; return {};
    }
    constexpr int chunkFrames = 4096;
    std::vector<short> samples(static_cast<size_t>(chunkFrames) * channels);
    auto wave = std::make_shared<WaveData>();
    wavecue::v3::Analysis energy(task.doEnergy,rate);
    std::unique_ptr<harmonic::Probe> harmonicProbe;
    if (task.doKey) harmonicProbe = std::make_unique<harmonic::Probe>(rate);
    RmsAccumulator rms;
    const uint64_t bucketFrames = std::max<uint32_t>(1, static_cast<uint32_t>(rate) / 20);
    const uint64_t expectedFrames = stb_vorbis_stream_length_in_samples(vorbis);
    uint64_t frames = 0;
    while (TaskCurrent(task)) {
        const int got = stb_vorbis_get_samples_short_interleaved(
            vorbis, channels, samples.data(), static_cast<int>(samples.size()));
        if (got <= 0) break;
        for (int i = 0; i < got; ++i, ++frames) {
            const size_t bin = static_cast<size_t>(frames / bucketFrames);
            if (bin >= 1000000) { error = L"OGG trop long pour cette version."; break; }
            if (!task.index && bin >= wave->peaks.size()) wave->peaks.resize(bin + 1, 0);
            int peak = 0;
            double mixed = 0, left=0, right=0;
            for (int ch = 0; ch < channels; ++ch) {
                const int sample = samples[static_cast<size_t>(i) * channels + ch];
                if(!task.index) peak = std::max(peak, sample < 0 ? -sample : sample);
                if(task.doEnergy && ch<2)(ch?right:left)=sample/32768.;
                mixed += static_cast<double>(sample);
            }
            if(!task.index) wave->peaks[bin] = static_cast<uint16_t>(
                std::max<int>(wave->peaks[bin], std::min(peak, 32767)));
            if(task.doEnergy)energy.add(left,channels==1?left:right);
            if (harmonicProbe) harmonicProbe->Add(static_cast<float>(mixed / (32768.0 * channels)));
            if(!task.index || bin<2500) rms.Add(*wave, bin, mixed / (32768.0 * channels));
        }
        if (!error.empty()) break;
        if (expectedFrames > 0 && !task.playing && !task.index && !task.batch)
            g_progress.store(static_cast<int>(std::min<uint64_t>(99, frames * 100 / expectedFrames)));
        Sleep(0);
    }
    stb_vorbis_close(vorbis);
    if (!TaskCurrent(task) || !error.empty()) return {};
    if (!frames || (!task.index && wave->peaks.empty())) {
        error = L"Aucun echantillon audio Vorbis exploitable."; return {};
    }
    if(task.doEnergy){
        wave->energyScore=energy.finish();
        wave->k1=energy.promote(wave->energyScore);
        wave->variant=energy.variant(wave->energyScore,wave->k1);
        wave->energyDone=true;
    }
    FinishDecodedWave(*wave, task, rms, harmonicProbe.get(), frames, static_cast<uint32_t>(rate));
    return wave;
}

// AIFF and AIFC are IFF containers with big-endian chunk lengths. Supported
// audio: signed PCM (8/16/24/32-bit), AIFC sowt (little-endian PCM),
// and AIFC fl32 / fl64 floating point.
uint32_t AiffU32(const unsigned char* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
uint16_t AiffU16(const unsigned char* p) {
    return static_cast<uint16_t>((uint16_t(p[0]) << 8) | p[1]);
}
bool AiffTag(const unsigned char* p, const char* tag) {
    return memcmp(p, tag, 4) == 0;
}
double AiffRate(const unsigned char* p) {
    const uint16_t exponent = AiffU16(p);
    if ((exponent & 0x7fff) == 0 || (exponent & 0x7fff) == 0x7fff ||
        (exponent & 0x8000)) return 0;
    uint64_t mantissa = 0;
    for (int i = 2; i < 10; ++i) mantissa = (mantissa << 8) | p[i];
    return std::ldexp(static_cast<double>(mantissa), (exponent & 0x7fff) - 16383 - 63);
}
std::shared_ptr<WaveData> DecodeAiff(const Task& task, std::wstring& error) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, task.path.c_str(), L"rb") != 0 || !f) {
        error = L"Impossible d'ouvrir ce fichier AIFF."; return {};
    }
    unsigned char form[12]{};
    if (fread(form, 1, sizeof(form), f) != sizeof(form) ||
        !AiffTag(form, "FORM") ||
        (!AiffTag(form + 8, "AIFF") && !AiffTag(form + 8, "AIFC"))) {
        fclose(f); error = L"En-tete AIFF invalide."; return {};
    }
    const bool aifc = AiffTag(form + 8, "AIFC");
    const uint64_t formEnd = uint64_t(AiffU32(form + 4)) + 8;
    if (formEnd < 12 || formEnd > task.stamp.size) {
        fclose(f); error = L"Taille AIFF invalide."; return {};
    }
    uint32_t channels = 0, framesDeclared = 0, bits = 0;
    double sampleRate = 0;
    int encoding = 0; // 0 = big endian integer, 1 = little endian integer, 2/3 = IEEE float
    uint64_t audioOffset = 0, audioBytes = 0;
    for (uint64_t pos = 12; pos + 8 <= formEnd;) {
        unsigned char header[8]{};
        if (_fseeki64(f, static_cast<__int64>(pos), SEEK_SET) != 0 ||
            fread(header, 1, 8, f) != 8) break;
        const uint64_t size = AiffU32(header + 4), start = pos + 8;
        if (start + size > formEnd) {
            fclose(f); error = L"Bloc AIFF incomplet."; return {};
        }
        if (AiffTag(header, "COMM")) {
            unsigned char comm[22]{};
            if (size < (aifc ? 22u : 18u) ||
                fread(comm, 1, aifc ? 22 : 18, f) != (aifc ? 22u : 18u)) {
                fclose(f); error = L"Bloc COMM AIFF invalide."; return {};
            }
            channels = AiffU16(comm);
            framesDeclared = AiffU32(comm + 2);
            bits = AiffU16(comm + 6);
            sampleRate = AiffRate(comm + 8);
            if (aifc) {
                if (AiffTag(comm + 18, "sowt")) encoding = 1;
                else if (AiffTag(comm + 18, "NONE") ||
                         AiffTag(comm + 18, "twos")) encoding = 0;
                else if (AiffTag(comm + 18, "fl32") ||
                         AiffTag(comm + 18, "FL32")) encoding = 2;
                else if (AiffTag(comm + 18, "fl64") ||
                         AiffTag(comm + 18, "FL64")) encoding = 3;
                else {
                    fclose(f);
                    error = L"Compression AIFF-C non prise en charge."; return {};
                }
            }
        } else if (AiffTag(header, "SSND")) {
            unsigned char sound[8]{};
            if (size < 8 || fread(sound, 1, 8, f) != 8) {
                fclose(f); error = L"Bloc SSND AIFF invalide."; return {};
            }
            const uint64_t offset = AiffU32(sound);
            if (offset > size - 8) {
                fclose(f); error = L"Decalage SSND AIFF invalide."; return {};
            }
            audioOffset = start + 8 + offset;
            audioBytes = size - 8 - offset;
        }
        pos = start + size + (size & 1u);
    }
    const uint32_t bytesPerSample = (bits + 7) / 8;
    const bool supported = (encoding <= 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) ||
                           (encoding == 2 && bits == 32) || (encoding == 3 && bits == 64);
    if (!supported || channels < 1 || channels > 32 ||
        !(sampleRate >= 1000 && sampleRate <= 768000) ||
        !audioOffset || !audioBytes) {
        fclose(f); error = L"Format ou donnees AIFF non pris en charge."; return {};
    }
    const uint64_t frameBytes = uint64_t(channels) * bytesPerSample;
    const uint64_t availableFrames = audioBytes / frameBytes;
    const uint64_t totalFrames = framesDeclared ?
        std::min<uint64_t>(framesDeclared, availableFrames) : availableFrames;
    if (!totalFrames || _fseeki64(f, static_cast<__int64>(audioOffset), SEEK_SET) != 0) {
        fclose(f); error = L"Aucune trame audio AIFF exploitable."; return {};
    }
    const uint32_t rate = static_cast<uint32_t>(std::llround(sampleRate));
    const uint64_t bucketFrames = std::max<uint32_t>(1, rate / 20);
    constexpr size_t chunkFrames = 4096;
    std::vector<unsigned char> samples(chunkFrames * static_cast<size_t>(frameBytes));
    auto wave = std::make_shared<WaveData>();
    wavecue::v3::Analysis energy(task.doEnergy,rate);
    std::unique_ptr<harmonic::Probe> harmonicProbe;
    if (task.doKey) harmonicProbe = std::make_unique<harmonic::Probe>(rate);
    RmsAccumulator rms;
    uint64_t frames = 0;
    while (TaskCurrent(task) && frames < totalFrames) {
        const size_t count = static_cast<size_t>(
            std::min<uint64_t>(chunkFrames, totalFrames - frames));
        const size_t got = fread(samples.data(), static_cast<size_t>(frameBytes), count, f);
        if (!got) break;
        for (size_t i = 0; i < got; ++i, ++frames) {
            const size_t bin = static_cast<size_t>(frames / bucketFrames);
            if (bin >= 1000000) { error = L"AIFF trop long pour cette version."; break; }
            if (!task.index && bin >= wave->peaks.size()) wave->peaks.resize(bin + 1, 0);
            int peak = 0;
            double mixed = 0, left=0, right=0;
            for (uint32_t ch = 0; ch < channels; ++ch) {
                const unsigned char* p = samples.data() +
                    (i * channels + ch) * bytesPerSample;
                int amplitude = 0;
                if (encoding <= 1) {
                    uint64_t raw = 0;
                    for (uint32_t j = 0; j < bytesPerSample; ++j)
                        raw = encoding == 1 ? (raw | (uint64_t(p[j]) << (j * 8)))
                                            : ((raw << 8) | p[j]);
                    const uint32_t width = bytesPerSample * 8;
                    int64_t signedSample = static_cast<int64_t>(raw);
                    if (raw & (uint64_t(1) << (width - 1)))
                        signedSample -= int64_t(1) << width;
                    const int64_t sample16 = width >= 16 ?
                        (signedSample / (int64_t(1) << (width - 16))) :
                        (signedSample * (int64_t(1) << (16 - width)));
                    amplitude = static_cast<int>(std::min<int64_t>(32767,
                        sample16 < 0 ? -sample16 : sample16));
                    if(task.doEnergy && ch<2)(ch?right:left)=sample16/32768.;
                    mixed += static_cast<double>(sample16) / 32768.0;
                } else {
                    uint64_t raw = 0;
                    for (uint32_t j = 0; j < bytesPerSample; ++j)
                        raw = (raw << 8) | p[j];
                    double sample = 0;
                    if (encoding == 2) {
                        uint32_t bits32 = static_cast<uint32_t>(raw);
                        float decoded = 0;
                        memcpy(&decoded, &bits32, sizeof(decoded));
                        sample = decoded;
                    } else {
                        memcpy(&sample, &raw, sizeof(sample));
                    }
                    if (std::isfinite(sample)) {
                        amplitude = static_cast<int>(std::min(32767.0,
                            std::fabs(sample) * 32767.0));
                        if(task.doEnergy && ch<2)(ch?right:left)=sample;
                        mixed += sample;
                    }
                }
                if(!task.index) peak = std::max(peak, amplitude);
            }
            if(!task.index) wave->peaks[bin] = static_cast<uint16_t>(
                std::max<int>(wave->peaks[bin], peak));
            if(task.doEnergy)energy.add(left,channels==1?left:right);
            if (harmonicProbe) harmonicProbe->Add(static_cast<float>(mixed / channels));
            if(!task.index || bin<2500) rms.Add(*wave, bin, mixed / channels);
        }
        if (!error.empty()) break;
        if (!task.playing && !task.index && !task.batch)
            g_progress.store(static_cast<int>(std::min<uint64_t>(99,
                frames * 100 / std::max<uint64_t>(1, totalFrames))));
        Sleep(0);
    }
    fclose(f);
    if (!TaskCurrent(task) || !error.empty()) return {};
    if (!frames || (!task.index && wave->peaks.empty())) {
        error = L"Lecture des echantillons AIFF impossible."; return {};
    }
    if(task.doEnergy){
        wave->energyScore=energy.finish();
        wave->k1=energy.promote(wave->energyScore);
        wave->variant=energy.variant(wave->energyScore,wave->k1);
        wave->energyDone=true;
    }
    FinishDecodedWave(*wave, task, rms, harmonicProbe.get(), frames, rate);
    return wave;
}

// Strictly sequential 16-bit PCM decode. Peak data uses only ~72 KB per 30 minutes.
std::shared_ptr<WaveData> DecodeWithMF(const Task& task, std::wstring& error) {
    IMFSourceReader* reader = nullptr;
    IMFMediaType* desired = nullptr;
    IMFMediaType* actual = nullptr;
    const DWORD stream = MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    std::shared_ptr<WaveData> wave;
    HRESULT hr = S_OK;
    std::wstring stage = L"ouverture du fichier";
    hr = wavecue::mp3::open(task.path, &reader);
    if (SUCCEEDED(hr)) { stage = L"creation du format"; hr = MFCreateMediaType(&desired); }
    if (SUCCEEDED(hr)) { stage = L"type audio"; hr = desired->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); }
    if (SUCCEEDED(hr)) { stage = L"format PCM"; hr = desired->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM); }
    if (SUCCEEDED(hr)) { stage = L"PCM 16 bits"; hr = desired->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16); }
    if (SUCCEEDED(hr)) { stage = L"activation du decodeur PCM"; hr = reader->SetCurrentMediaType(stream, nullptr, desired); }
    if (SUCCEEDED(hr)) { stage = L"lecture du format PCM"; hr = reader->GetCurrentMediaType(stream, &actual); }
    UINT32 rate = 0, channels = 0, bits = 0;
    if (SUCCEEDED(hr)) { stage = L"frequence audio"; hr = actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate); }
    if (SUCCEEDED(hr)) { stage = L"canaux audio"; hr = actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels); }
    if (SUCCEEDED(hr)) { stage = L"bits audio"; hr = actual->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits); }
    if (FAILED(hr) || rate == 0 || channels == 0 || channels > 32 || bits != 16) {
        wchar_t hrCode[32]{};
        swprintf_s(hrCode, 32, L"0x%08lX", static_cast<unsigned long>(hr));
        error = L"Echec Media Foundation (" + stage + L", " + hrCode + L").";
    } else {
        wave = std::make_shared<WaveData>();
        wavecue::v3::Analysis energy(task.doEnergy,rate);
        std::unique_ptr<harmonic::Probe> harmonicProbe;
        if (task.doKey) harmonicProbe = std::make_unique<harmonic::Probe>(static_cast<int>(rate));
        RmsAccumulator rms;
        const uint64_t bucketFrames = std::max<UINT32>(1, rate / 20); // ~50 ms
        uint64_t frameCount = 0;
        uint64_t estimatedFrames = 0;
        PROPVARIANT prop;
        PropVariantInit(&prop);
        if (SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &prop)) &&
            prop.vt == VT_UI8) estimatedFrames = prop.uhVal.QuadPart * rate / 10000000u;
        PropVariantClear(&prop);
        bool finished = false;
        while (!finished && TaskCurrent(task)) {
            DWORD flags = 0;
            IMFSample* sample = nullptr;
            hr = reader->ReadSample(stream, 0, nullptr, &flags, nullptr, &sample);
            if (FAILED(hr)) {
                error = L"Erreur de lecture audio pendant l'analyse.";
                if (sample) sample->Release();
                wave.reset();
                break;
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) finished = true;
            if (sample) {
                IMFMediaBuffer* buffer = nullptr;
                hr = sample->ConvertToContiguousBuffer(&buffer);
                if (SUCCEEDED(hr) && buffer) {
                    BYTE* bytes = nullptr;
                    DWORD maxLength = 0, length = 0;
                    hr = buffer->Lock(&bytes, &maxLength, &length);
                    if (SUCCEEDED(hr)) {
                        const auto* pcm = reinterpret_cast<const int16_t*>(bytes);
                        const uint64_t frames = length / (sizeof(int16_t) * channels);
                        for (uint64_t i = 0; i < frames; ++i, ++frameCount) {
                            size_t bin = static_cast<size_t>(frameCount / bucketFrames);
                            if (bin >= 1000000) { error = L"Morceau trop long pour cette version."; break; }
                            if(!task.index && bin >= wave->peaks.size()) wave->peaks.resize(bin + 1, 0);
                            int maximum = 0;
                            double mixed = 0, left=0, right=0;
                            for (UINT32 ch = 0; ch < channels; ++ch) {
                                const int sample = static_cast<int>(pcm[i * channels + ch]);
                                if(!task.index) maximum = std::max(maximum, sample < 0 ? -sample : sample);
                                if(task.doEnergy && ch<2)(ch?right:left)=sample/32768.;
                                mixed += static_cast<double>(sample);
                            }
                            if(!task.index) wave->peaks[bin] = static_cast<uint16_t>(
                                std::max<int>(wave->peaks[bin], std::min(maximum, 32767)));
                            if(task.doEnergy)energy.add(left,channels==1?left:right);
                            if (harmonicProbe) harmonicProbe->Add(static_cast<float>(mixed / (32768.0 * channels)));
                            if(!task.index || bin<2500) rms.Add(*wave, bin, mixed / (32768.0 * channels));
                        }
                        buffer->Unlock();
                        if (!error.empty()) wave.reset();
                    }
                    buffer->Release();
                }
                sample->Release();
                if (FAILED(hr)) { error = L"Erreur de conversion PCM."; wave.reset(); break; }
                if (!wave) break;
            }
            if (estimatedFrames > 0) {
                const int pct = static_cast<int>(std::min<uint64_t>(99, (frameCount / std::max<uint64_t>(1, estimatedFrames / 100))));
                if (!task.playing && !task.index && !task.batch) g_progress.store(pct);
            }
            // Yield occasionally to avoid competing aggressively with Winamp's audio thread.
            Sleep(0);
        }
        if (!TaskCurrent(task)) wave.reset();
        if (wave && frameCount && (task.index || !wave->peaks.empty())) {
            if(task.doEnergy){
                wave->energyScore=energy.finish();
                wave->k1=energy.promote(wave->energyScore);
                wave->variant=energy.variant(wave->energyScore,wave->k1);
                wave->energyDone=true;
            }
            FinishDecodedWave(*wave, task, rms, harmonicProbe.get(), frameCount, rate);
        }
        else if (wave) { error = L"Aucune donnee audio exploitable."; wave.reset(); }
    }
    if (actual) actual->Release();
    if (desired) desired->Release();
    if (reader) reader->Release();
    return wave;
}
