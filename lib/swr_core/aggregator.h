#pragma once
// Агрегація каналів за вікно (15 с): середнє, min, max. NAN-значення пропускаються.
#include <cmath>

namespace swr {

template <int N>
class Aggregator {
 public:
  Aggregator() { reset(); }
  void reset() {
    for (int i = 0; i < N; ++i) { sum_[i] = 0; cnt_[i] = 0; mn_[i] = INFINITY; mx_[i] = -INFINITY; }
  }
  void add(int ch, float v) {
    if (ch < 0 || ch >= N || std::isnan(v)) return;
    sum_[ch] += v; ++cnt_[ch];
    if (v < mn_[ch]) mn_[ch] = v;
    if (v > mx_[ch]) mx_[ch] = v;
  }
  float avg(int ch) const { return cnt_[ch] ? static_cast<float>(sum_[ch] / cnt_[ch]) : NAN; }
  float min(int ch) const { return cnt_[ch] ? mn_[ch] : NAN; }
  float max(int ch) const { return cnt_[ch] ? mx_[ch] : NAN; }
  int count(int ch) const { return cnt_[ch]; }
 private:
  double sum_[N]; int cnt_[N]; float mn_[N], mx_[N];
};

}  // namespace swr
