#include "AudioCore.h"

#include "Sandbox.h"

namespace jm {

AudioCore::AudioCore() {
    for (int m = 0; m < MixCount; ++m) masterSmooth[m].reset(kRate, 0.02);
}

AudioCore::~AudioCore() {
    current.store(nullptr);
}

void AudioCore::publish(std::unique_ptr<Graph> g) {
    g->generation = nextGen++;
    Graph* raw = g.get();
    if (live) retired.push_back(std::move(live));
    live = std::move(g);
    current.store(raw, std::memory_order_seq_cst);
    collectGarbage();
}

// Retiring: swap the pointer first, then note the block count. Any block that finishes after that count
// started after the swap, so once the count has moved past it nobody can still hold the old pointer.
void AudioCore::startCapture(std::shared_ptr<Capture> c) {
    capture.store(c.get(), std::memory_order_seq_cst);
    if (captureLive) retiredVoice.push_back({std::move(captureLive), nullptr, blocksRendered.load(std::memory_order_seq_cst) + 1});
    captureLive = std::move(c);
}

void AudioCore::stopCapture() {
    capture.store(nullptr, std::memory_order_seq_cst);
    if (captureLive) retiredVoice.push_back({std::move(captureLive), nullptr, blocksRendered.load(std::memory_order_seq_cst) + 1});
}

void AudioCore::play(std::unique_ptr<PlayClip> c) {
    if (c) {
        c->id = nextClipId++;
        c->start = juce::jlimit(0, int(c->l.size()), c->start);
    }
    clip.store(c.get(), std::memory_order_seq_cst);
    if (clipLive) retiredVoice.push_back({nullptr, std::move(clipLive), blocksRendered.load(std::memory_order_seq_cst) + 1});
    clipLive = std::move(c);
}

int AudioCore::playPosition() const {
    if (!clipLive) return 0;
    const uint64_t s = clipState.load(std::memory_order_acquire);
    return uint32_t(s >> 32) == uint32_t(clipLive->id) ? int(uint32_t(s)) : clipLive->start; // not started yet: its start
}

bool AudioCore::playFinished() const {
    if (!clipLive) return true;
    const uint64_t s = clipState.load(std::memory_order_acquire);
    return uint32_t(s >> 32) == uint32_t(clipLive->id) && int(uint32_t(s)) >= int(clipLive->l.size());
}

int AudioCore::playSound(std::shared_ptr<const Sound> s, const float gains[MixCount], bool loop) {
    if (!s || s->l.empty()) return -1;
    int pick = -1;
    for (int i = 0; i < kVoices && pick < 0; ++i)
        if (!soundPlaying(i)) pick = i;
    if (pick < 0) { // all busy: take the one that started longest ago
        pick = 0;
        for (int i = 1; i < kVoices; ++i)
            if (voiceAge[i] < voiceAge[pick]) pick = i;
    }
    Voice& v = voices[size_t(pick)];
    for (int m = 0; m < MixCount; ++m) v.gain[m].store(gains[m], std::memory_order_relaxed);
    v.loop.store(loop, std::memory_order_relaxed);
    v.stop.store(false, std::memory_order_relaxed);
    v.sound.store(s.get(), std::memory_order_seq_cst); // swap first, then retire the old one (see startCapture)
    if (voiceHeld[pick]) retiredVoice.push_back({nullptr, nullptr, blocksRendered.load(std::memory_order_seq_cst) + 1, std::move(voiceHeld[pick])});
    voiceHeld[pick] = std::move(s);
    v.start.fetch_add(1, std::memory_order_seq_cst);
    voiceAge[pick] = ++voiceClock;
    return pick;
}

void AudioCore::stopSound(int i) {
    if (i >= 0 && i < kVoices) voices[size_t(i)].stop.store(true, std::memory_order_relaxed);
}

void AudioCore::stopAllSounds() {
    for (int i = 0; i < kVoices; ++i) stopSound(i);
}

bool AudioCore::soundPlaying(int i) const {
    if (i < 0 || i >= kVoices || !voiceHeld[i]) return false;
    const Voice& v = voices[size_t(i)];
    return v.finished.load(std::memory_order_acquire) != v.start.load(std::memory_order_acquire);
}

/** Audio thread: every soundboard voice into the mix buses (before master levels). */
void AudioCore::addSounds(int liveMixes) {
    for (auto& v : voices) {
        const Sound* s = v.sound.load(std::memory_order_seq_cst);
        if (!s) continue;
        const uint32_t st = v.start.load(std::memory_order_acquire);
        if (st != v.seen) {
            v.seen = st;
            v.pos = 0;
            v.fade = -1;
            v.done = false;
        }
        if (v.done) continue;
        if (v.stop.load(std::memory_order_relaxed) && v.fade < 0) v.fade = 240; // 5 ms
        float g[MixCount];
        for (int m = 0; m < MixCount; ++m) g[m] = m < liveMixes ? v.gain[m].load(std::memory_order_relaxed) : 0.0f;
        const size_t len = s->l.size();
        const bool loop = v.loop.load(std::memory_order_relaxed);
        for (int i = 0; i < kBlock; ++i) {
            if (v.pos >= len) {
                if (loop && len > 0) v.pos = 0;
                else { v.done = true; break; }
            }
            float a = 1.0f;
            if (v.fade >= 0) {
                a = float(v.fade) / 240.0f;
                if (v.fade-- == 0) { v.done = true; break; }
            }
            if (v.pos < 48) a *= float(v.pos) / 48.0f; // 1 ms fade-in: no click
            const float l = s->l[v.pos] * a, r = s->r[v.pos] * a;
            ++v.pos;
            for (int m = 0; m < liveMixes; ++m) {
                if (g[m] == 0.0f) continue;
                mixBuf[m].getWritePointer(0)[i] += l * g[m];
                mixBuf[m].getWritePointer(1)[i] += r * g[m];
            }
        }
        if (v.done) v.finished.store(st, std::memory_order_release);
    }
}

void AudioCore::collectGarbage() {
    if (!retiredVoice.empty()) {
        // Every block loads the pointers afresh, so once a block that started after the swap has finished
        // (or the audio thread is between blocks) nothing can still be using the old object.
        const bool idle = !rendering.load(std::memory_order_seq_cst);
        const uint64_t done = blocksRendered.load(std::memory_order_seq_cst);
        retiredVoice.erase(std::remove_if(retiredVoice.begin(), retiredVoice.end(), [&](const Retired& r) { return idle || done > r.afterBlock; }),
                           retiredVoice.end());
    }
    if (retired.empty()) return;
    // Safe to free a retired graph when the audio thread has started a block with a newer one,
    // or when it isn't inside a block at all (its next block will load the newest graph).
    const bool idle = !rendering.load(std::memory_order_seq_cst);
    const uint64_t seen = seenGen.load(std::memory_order_seq_cst);
    const uint64_t newest = live ? live->generation : 0;
    retired.erase(std::remove_if(retired.begin(), retired.end(),
                                 [&](const std::unique_ptr<Graph>& r) { return idle || r->generation < seen || seen == newest; }),
                  retired.end());
}

OutputTap* AudioCore::claimTap(int mix, uint32_t targetFrames) {
    for (auto& t : taps)
        if (t.mix.load() < 0) {
            t.reader.setTarget(targetFrames);
            t.mix.store(mix);
            return &t;
        }
    return nullptr;
}

void AudioCore::releaseTap(OutputTap* t) {
    if (t) t->mix.store(-1);
}

void AudioCore::releaseAllTaps() {
    for (auto& t : taps) t.mix.store(-1);
}

void AudioCore::setMaster(int mix, float gain) {
    if (mix >= 0 && mix < MixCount) master[mix].store(gain);
}

void AudioCore::render(float* out, uint32_t frames) {
    rendering.store(true, std::memory_order_seq_cst);
    Graph* g = current.load(std::memory_order_seq_cst);
    if (g) seenGen.store(g->generation, std::memory_order_seq_cst);

    uint32_t done = 0;
    while (done < frames) {
        if (outPos >= uint32_t(kBlock)) {
            if (g) {
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                processBlock(*g);
                const float took = float(juce::Time::getMillisecondCounterHiRes() - t0);
                if (took > worstMs.load(std::memory_order_relaxed)) worstMs.store(took, std::memory_order_relaxed);
            } else
                for (auto& b : mixOut) std::fill(std::begin(b), std::end(b), 0.0f);
            for (auto& t : taps) {
                const int m = t.mix.load(std::memory_order_relaxed);
                if (m >= 0 && m < MixCount) t.ring.write(mixOut[m], kBlock);
            }
            for (int m = 0; m < MixCount; ++m) // mixes sent straight to OBS
                if (auto* s = shares[m].load(std::memory_order_acquire)) jmMixWrite(s, mixOut[m], kBlock);
            outPos = 0;
            blocksRendered.fetch_add(1, std::memory_order_release); // orders this block's reads/writes of voice buffers before the count the cleanup trusts
        }
        const uint32_t n = std::min<uint32_t>(frames - done, uint32_t(kBlock) - outPos);
        std::memcpy(out + done * 2, outBlock + outPos * 2, sizeof(float) * n * 2);
        outPos += n;
        done += n;
    }
    rendering.store(false, std::memory_order_seq_cst);
}

static inline float softClip(float x) {
    // Transparent below -1 dBFS, then rounds off smoothly so overs never hard-clip.
    constexpr float knee = 0.89f;
    const float a = std::abs(x);
    if (a <= knee) return x;
    const float over = (a - knee) / (1.0f - knee);
    const float y = knee + (1.0f - knee) * std::tanh(over);
    return x < 0 ? -y : y;
}

void AudioCore::processBlock(const Graph& g) {
    juce::ScopedNoDenormals noDenormals;
    const int live = mixCount.load(std::memory_order_relaxed);
    for (int m = 0; m < live; ++m) mixBuf[m].clear();
    Capture* const cap = capture.load(std::memory_order_seq_cst);

    // Pass 1: sum each channel's sources and hand the block to its effects host. Hosts for different
    // channels then work in parallel (one process each) while we carry on.
    for (const auto& ch : g.channels) {
        ChannelRt& rt = *ch.rt;
        if (!rt.smoothInit) {
            for (int m = 0; m < MixCount; ++m) {
                rt.smooth[m].reset(kRate, 0.02);
                rt.smooth[m].setCurrentAndTargetValue(rt.gain[m].load(std::memory_order_relaxed));
            }
            rt.smoothInit = true;
        }
        rt.buf.clear();
        float* L = rt.buf.getWritePointer(0);
        float* R = rt.buf.getWritePointer(1);
        for (Source* s : ch.sources) {
            s->reader.pull(pullBuf, kBlock);
            for (int i = 0; i < kBlock; ++i) {
                L[i] += pullBuf[i * 2];
                R[i] += pullBuf[i * 2 + 1];
            }
        }
        switch (rt.chanMode.load(std::memory_order_relaxed)) {
            case 1:
                for (int i = 0; i < kBlock; ++i) L[i] = R[i] = 0.5f * (L[i] + R[i]);
                break;
            case 2: std::memcpy(R, L, sizeof(float) * kBlock); break;
            case 3: std::memcpy(L, R, sizeof(float) * kBlock); break;
            default: break;
        }
        float trim = rt.trim.load(std::memory_order_relaxed);
        if (cap && cap->rt == &rt) {
            const int w = cap->written.load(std::memory_order_relaxed), room = int(cap->l.size()) - w;
            if (room > 0) {
                const int n = std::min(room, kBlock);
                std::memcpy(cap->l.data() + w, L, sizeof(float) * size_t(n));
                std::memcpy(cap->r.data() + w, R, sizeof(float) * size_t(n));
                cap->written.store(w + n, std::memory_order_release);
            }
        }
        if (rt.invert.load(std::memory_order_relaxed)) trim = -trim;
        if (trim != 1.0f) rt.buf.applyGain(trim);
        rt.peakIn.push(rt.buf.getMagnitude(0, kBlock));
        if (ch.fx) ch.fx->begin(L, R);
    }

    // Pass 2: collect. A host that crashed, hung or ran late leaves its channel dry for this block,
    // so the mix never stops.
    const double deadline = juce::Time::getMillisecondCounterHiRes() + kFxBudgetMs;
    for (const auto& ch : g.channels)
        if (ch.fx) ch.fx->finish(ch.rt->buf.getWritePointer(0), ch.rt->buf.getWritePointer(1), deadline);

    for (const auto& ch : g.channels) {
        ChannelRt& rt = *ch.rt;
        const float* L = rt.buf.getReadPointer(0);
        const float* R = rt.buf.getReadPointer(1);

        // 3. Send to every mix with smoothed per-mix levels.
        for (int m = 0; m < live; ++m) {
            auto& sm = rt.smooth[m];
            sm.setTargetValue(rt.gain[m].load(std::memory_order_relaxed));
            float* dl = mixBuf[m].getWritePointer(0);
            float* dr = mixBuf[m].getWritePointer(1);
            float peak = 0.0f;
            if (!sm.isSmoothing()) {
                const float gv = sm.getCurrentValue();
                if (gv == 0.0f) {
                    rt.peakOut[m].push(0.0f);
                    continue;
                }
                for (int i = 0; i < kBlock; ++i) {
                    const float l = L[i] * gv, r = R[i] * gv;
                    dl[i] += l;
                    dr[i] += r;
                    peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
                }
            } else {
                for (int i = 0; i < kBlock; ++i) {
                    const float gv = sm.getNextValue();
                    const float l = L[i] * gv, r = R[i] * gv;
                    dl[i] += l;
                    dr[i] += r;
                    peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
                }
            }
            rt.peakOut[m].push(peak);
        }
    }

    addSounds(live);

    // 4. Master level, clip guard, interleave.
    const bool guard = clipGuard.load(std::memory_order_relaxed);
    for (int m = 0; m < MixCount; ++m) {
        if (m >= live) {
            std::fill(std::begin(mixOut[m]), std::end(mixOut[m]), 0.0f);
            continue;
        }
        auto& sm = masterSmooth[m];
        sm.setTargetValue(master[m].load(std::memory_order_relaxed));
        const float* l = mixBuf[m].getReadPointer(0);
        const float* r = mixBuf[m].getReadPointer(1);
        float* o = mixOut[m];
        float peak = 0.0f;
        for (int i = 0; i < kBlock; ++i) {
            const float gv = sm.getNextValue();
            float a = l[i] * gv, b = r[i] * gv;
            if (guard) {
                a = softClip(a);
                b = softClip(b);
            }
            o[i * 2] = a;
            o[i * 2 + 1] = b;
            peak = std::max(peak, std::max(std::abs(a), std::abs(b)));
        }
        masterPeak[m].push(peak);
    }
    addTestTone(outBlock);
    addClip(outBlock);
}

void AudioCore::addClip(float* o) {
    const PlayClip* c = clip.load(std::memory_order_seq_cst);
    if (!c) {
        clipPlaying = 0;
        return;
    }
    if (c->id != clipPlaying) {
        clipPlaying = c->id;
        clipAt = c->start;
    }
    const int len = int(c->l.size());
    if (clipAt >= len) return;
    // Follows the Monitor level (so it plays as loud as your own mic would), with a 3 ms fade-in.
    const float gv = master[0].load(std::memory_order_relaxed);
    const bool guard = clipGuard.load(std::memory_order_relaxed);
    for (int i = 0; i < kBlock && clipAt < len; ++i, ++clipAt) {
        const float fade = std::min(1.0f, float(clipAt - c->start) / 144.0f);
        float a = o[i * 2] + c->l[size_t(clipAt)] * gv * fade, b = o[i * 2 + 1] + c->r[size_t(clipAt)] * gv * fade;
        if (guard) {
            a = softClip(a);
            b = softClip(b);
        }
        o[i * 2] = a;
        o[i * 2 + 1] = b;
    }
    clipState.store((uint64_t(uint32_t(c->id)) << 32) | uint32_t(clipAt), std::memory_order_release);
}

void AudioCore::addTestTone(float* o) {
    // Two soft bell notes (A5 then E6), about -14 dBFS, 0.9 s in all. Added after the master level so it
    // plays even with the Monitor fader down: it tests the device, not the mix.
    if (toneStart.exchange(false, std::memory_order_relaxed)) tonePos = 0;
    if (tonePos < 0) return;
    constexpr int len = int(kRate * 0.9);
    constexpr double twoPi = 6.283185307179586;
    for (int i = 0; i < kBlock && tonePos < len; ++i, ++tonePos) {
        const double t = tonePos / kRate;
        const double t2 = t - 0.16;
        double v = std::sin(twoPi * 880.0 * t) * std::exp(-t / 0.18) * std::min(1.0, t / 0.004);
        if (t2 > 0) v += std::sin(twoPi * 1318.51 * t2) * std::exp(-t2 / 0.22) * std::min(1.0, t2 / 0.004);
        const float s = float(v * 0.2);
        o[i * 2] += s;
        o[i * 2 + 1] += s;
    }
    if (tonePos >= len) tonePos = -1;
}

} // namespace jm
