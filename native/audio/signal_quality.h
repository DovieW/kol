#pragma once
#include <QByteArrayView>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <vector>

namespace kol {
// 16 kHz mono PCM. Compare short windows with the quietest part of the
// sample. Pitch correlation is supporting evidence, not speech recognition.
struct SignalQuality {
    double floor = -96, level = -96, clipped = 0, voiced = 0;
    int frames = 0;
    bool weak() const {
        return frames >= 40 && (level < -64 || (level - floor < 3 && voiced < .08));
    }
    double score() const {
        return std::min(42.,level-floor) + 18*voiced + std::min(0.,level+25)*.35 -
               std::min(32.,clipped*1200);
    }
};
inline SignalQuality analyzeSignal(QByteArrayView pcm) {
    constexpr int n = 320;
    SignalQuality q;
    std::vector<double> levels;
    int clipped = 0, voiced = 0;
    for (qsizetype i=0; i+2*n<=pcm.size(); i+=2*n) {
        double samples[n], mean=0, power=0;
        for (int j=0;j<n;++j) {
            samples[j]=qFromLittleEndian<qint16>(pcm.data()+i+2*j)/32768.;
            mean+=samples[j];
            clipped+=std::abs(samples[j])>.985;
        }
        for (double& x:samples) {
            x-=mean/n;
            power+=x*x;
        }
        levels.push_back(10*std::log10(std::max(1e-10,power/n)));
        if (levels.back() < -62) continue;
        for (int lag=40;lag<=200;lag+=4) {
            double cross=0, energy=0;
            for (int j=lag;j<n;j+=4) {
                const double a=samples[j], b=samples[j-lag];
                cross+=a*b;
                energy+=a*a+b*b;
            }
            if (2*cross > .62*energy) { ++voiced; break; }
        }
    }
    q.frames=int(levels.size());
    if (q.frames) {
        std::sort(levels.begin(),levels.end());
        q.floor=levels[q.frames/10];
        q.level=levels[q.frames*9/10];
        q.voiced=double(voiced)/q.frames;
        q.clipped=double(clipped)/(n*q.frames);
    }
    return q;
}
}
