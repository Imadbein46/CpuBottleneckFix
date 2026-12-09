// Calibration of the A/B test: with NO real effect the share of runs that wrongly say "helps" or "hurts" should equal the
// nominal 5% of a 95% confidence interval (2.5% per direction). Run: g++ -std=c++17 -O2 -I src tests/ab_calibration.cpp src/ab_test.cpp && ./a.out
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>
#include "../src/ab_test.h"
using namespace cbf;
struct Rng { uint64_t s; explicit Rng(uint64_t x):s(x){} uint64_t next(){ s^=s>>12; s^=s<<25; s^=s>>27; return s*2685821657736338717ull; } double uni(){ return (next()>>11)*(1.0/9007199254740992.0);} double normal(){ double u=uni(),v=uni(); if(u<1e-12)u=1e-12; return std::sqrt(-2*std::log(u))*std::cos(6.283185307179586*v);} };
int main(){
  const int N=100000;
  for (double noise : {0.005, 0.015, 0.03, 0.06}) for (double dropRate : {0.0, 0.10}) {
    Rng rng(42); const auto sched=AbSchedule(12); int fa=0, helps=0, hurts=0, valid=0;
    for(int r=0;r<N;++r){ std::vector<AbBlock> b; double slope=(rng.uni()*2-1)*0.04;
      for(int i=0;i<12;++i){ double t=(i-5.5)/5.5; AbBlock x; x.fixOn=sched[i]; x.valid=rng.uni()>=dropRate; x.meanFrameMs=12*(1+slope*t+noise*rng.normal()); b.push_back(x);}
      AbResult res=AnalyzeAb(b,0.0);   // minEffect = 0: the pure confidence-interval error rate
      if(res.validBlocks>=8){ ++valid; if(res.verdict==AbVerdict::Helps) ++helps; if(res.verdict==AbVerdict::Hurts) ++hurts; } }
    double rate=double(helps+hurts)/valid; double se=std::sqrt(rate*(1-rate)/valid);
    std::printf("noise %4.1f%%, blocks lost %2.0f%%: false alarm %.3f%% +- %.2f%%  (helps %.2f%%, hurts %.2f%%) over %d runs with a verdict possible\n",noise*100,dropRate*100,rate*100,se*100,100.0*helps/valid,100.0*hurts/valid,valid);
  }
}
