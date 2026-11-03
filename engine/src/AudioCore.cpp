#include "AudioCore.h"

namespace jm {

AudioCore::AudioCore() {
    for (int m = 0; m < MixCount; ++m) masterSmooth[m].reset(kRate, 0.02);
    midi.ensureSize(256);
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

void AudioCore::collectGarbage() {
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
            if (g) processBlock(*g);
            else {
                std::fill(std::begin(outBlock), std::end(outBlock), 0.0f);
                std::fill(std::begin(streamBlock), std::end(streamBlock), 0.0f);
            }
            if (streamOn.load(std::memory_order_relaxed)) streamRing.write(streamBlock, kBlock);
            outPos = 0;
            blocksRendered.fetch_add(1, std::memory_order_relaxed);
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
    for (auto& b : mixBuf) b.clear();

    for (const auto& ch : g.channels) {
        ChannelRt& rt = *ch.rt;
        if (!rt.smoothInit) {
            for (int m = 0; m < MixCount; ++m) {
                rt.smooth[m].reset(kRate, 0.02);
                rt.smooth[m].setCurrentAndTargetValue(rt.gain[m].load(std::memory_order_relaxed));
            }
            rt.smoothInit = true;
        }

        // 1. Sum every source feeding this channel.
        chanBuf.clear();
        float* L = chanBuf.getWritePointer(0);
        float* R = chanBuf.getWritePointer(1);
        for (Source* s : ch.sources) {
            s->reader.pull(pullBuf, kBlock);
            for (int i = 0; i < kBlock; ++i) {
                L[i] += pullBuf[i * 2];
                R[i] += pullBuf[i * 2 + 1];
            }
        }
        const float trim = rt.trim.load(std::memory_order_relaxed);
        if (trim != 1.0f) chanBuf.applyGain(trim);
        rt.peakIn.push(chanBuf.getMagnitude(0, kBlock));

        // 2. Plugin chain.
        for (PluginSlot* p : ch.chain) {
            if (p->bypass.load(std::memory_order_relaxed) || !p->instance) continue;
            midi.clear();
            if (p->channels == 1) {
                float* m = monoBuf.getWritePointer(0);
                for (int i = 0; i < kBlock; ++i) m[i] = 0.5f * (L[i] + R[i]);
                p->instance->processBlock(monoBuf, midi);
                chanBuf.copyFrom(0, 0, monoBuf, 0, 0, kBlock);
                chanBuf.copyFrom(1, 0, monoBuf, 0, 0, kBlock);
            } else {
                p->instance->processBlock(chanBuf, midi);
            }
        }

        // 3. Send to both mixes with smoothed per-mix levels.
        for (int m = 0; m < MixCount; ++m) {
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

    // 4. Master level, clip guard, interleave.
    const bool guard = clipGuard.load(std::memory_order_relaxed);
    float* outs[MixCount] = {outBlock, streamBlock};
    for (int m = 0; m < MixCount; ++m) {
        auto& sm = masterSmooth[m];
        sm.setTargetValue(master[m].load(std::memory_order_relaxed));
        const float* l = mixBuf[m].getReadPointer(0);
        const float* r = mixBuf[m].getReadPointer(1);
        float* o = outs[m];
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
}

} // namespace jm
