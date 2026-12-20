#include "arrangement.h"

namespace app::music {

// Northwind. A D minor theme, a quieter answer in F and a return in D major.
// Each line remains editable, including the rests between wind phrases.
Arrangement symphony() {
  Arrangement score;
  score.bpm=104;
  score.hall=42;
  score.humanize=57;
  score.parts={
    {Voice::Violins,70,-60}, {Voice::Violin,56,-35}, {Voice::Viola,60,-10},
    {Voice::Cello,66,35}, {Voice::DoubleBass,62,52}, {Voice::PizzCello,52,18},
    {Voice::Flute,63,-22}, {Voice::Oboe,64,12}, {Voice::Clarinet,64,-12},
    {Voice::Bassoon,54,26}, {Voice::Piccolo,34,-41},
    {Voice::Horn,62,-30}, {Voice::Trumpet,57,15}, {Voice::Trombone,51,33},
    {Voice::Tuba,52,48}, {Voice::Harp,70,-64}, {Voice::MandolinA50,78,43},
    {Voice::Timpani,62,-15}, {Voice::Glockenspiel,39,56}, {Voice::Chimes,40,-49}
  };
  constexpr int tune[][8]={
    {69,0,74,76,77,76,74,0}, {70,0,74,0,77,0,76,74},
    {72,0,69,0,65,69,72,77}, {76,0,74,72,67,0,0,0},
    {70,0,74,0,79,77,76,74}, {77,0,76,74,69,0,65,0},
    {64,69,73,76,79,0,76,73}, {74,0,0,0,0,0,0,0},
    {69,72,77,0,76,74,72,0}, {67,0,72,0,76,0,74,72},
    {74,0,69,0,65,0,64,65}, {62,0,65,0,70,0,0,0},
    {67,69,70,74,79,0,77,0}, {77,0,76,74,72,0,69,0},
    {73,0,76,0,79,0,81,0}, {76,0,0,0,73,0,69,0},
    {69,0,74,76,78,76,74,0}, {71,0,74,0,79,0,78,74},
    {78,0,74,0,71,74,78,81}, {76,0,74,73,69,0,0,0},
    {71,0,74,0,79,81,83,79}, {76,0,79,0,83,0,79,76},
    {76,0,73,0,69,73,76,81}, {74,0,0,0,0,0,0,0}
  };
  // Bass root and closed-position chord tones just above the bass.
  constexpr int harmony[][4]={
    {38,57,62,65}, {34,58,62,65}, {41,57,60,65}, {36,55,60,64},
    {43,55,58,62}, {38,57,62,65}, {33,57,61,64}, {38,57,62,65},
    {41,57,60,65}, {36,55,60,64}, {38,57,62,65}, {34,58,62,65},
    {43,55,58,62}, {41,57,60,65}, {33,57,61,64}, {33,57,61,64},
    {38,57,62,66}, {43,55,59,62}, {35,54,59,62}, {33,57,61,64},
    {43,55,59,62}, {40,55,59,64}, {33,57,61,64}, {38,57,62,66}
  };
  static_assert(std::size(tune)==std::size(harmony));
  score.bars=std::size(tune);
  for (int bar=0;bar<score.bars;++bar) {
    const auto& [root,low,mid,high]=harmony[bar];
    const bool bridge=bar>=8 && bar<16, finale=bar>=16, last=bar==23;
    const int touch=bridge ? 50+(bar-8)*4 : finale ? 82+(bar-16)*2 : 59+bar*3;
    const auto put=[&](int part,int tick,int key,int length,int style=Natural,int change=0) {
      score.parts[part].at(8*bar+tick)={key,-1,length,std::clamp(touch+change,1,100),style};
    };
    for (int i=0;i<8;++i) {
      const int key=tune[bar][i];
      if (!key) continue;
      const int voice=bar<4 ? 7 : bar<8 ? 0 : bar<12 ? 8 : bar<16 ? 6 : 0;
      const int accent=i==0 ? 4 : i%2 ? -10 : -4;
      put(voice,i,key,last || bar==7 ? 4 : 2,Legato,accent);
      if (finale && (i%2==0 || bar==22)) put(12,i,key-12,last ? 4 : 1,i==0 ? Accent : Natural,-5);
      if (bar>=4 && bar<8 && i%2==0) put(6,i,key+12,1,Natural,-5);
    }
    put(2,0,low,4,Legato,-6);
    put(3,0,root+12,last ? 4 : 2,Legato);
    if (!last) put(3,4,mid-12,2,Legato,-3);
    if (!bridge || bar>=14) put(4,0,root,4,bar%4 ? Natural : Accent);
    if (bridge || bar<4) {
      put(5,0,root<36 ? root+12 : root,1);
      put(5,4,root+7,1,Staccato,-6);
    }
    if (bar<4 || bridge) put(0,0,high,4,Legato,-10);
    if (bar>=4) put(1,0,mid+12,4,Legato,-8);
    if (!bridge || bar>=12) put(9,0,low-12,3,Natural,-7);
    if (bar<4 || finale) put(8,2,mid,last ? 3 : 2,Legato,-6);
    if (bar>=4 && !bridge) {
      put(11,0,high,4,Legato,-3);
      put(13,0,mid-12,bar<16 ? 2 : 4);
      if (finale || bar==7) put(14,0,root,bar%2 ? 4 : 2);
    }
    if (bar>=20) put(10,0,tune[bar][0]+12,last ? 3 : 1,Natural,-10);
    if (bar<16 && bar!=7) {
      for (int i=0;i<4;++i) put(15,i*2,harmony[bar][i]+(i==0?12:0),1,Natural,-5);
    }
    if (bridge) {
      put(16,0,high+12,2,Tremolo);
      put(16,4,mid+12,2,Tremolo,-6);
    }
    if (bar%4==3 || (finale && bar%2==0)) put(17,0,root<41 ? root+12 : root,2,Accent);
    if (bar==6 || bar==15 || bar==22) put(17,4,45,2,Tremolo,-8);
    if (bar%4==0 || bar==23) put(18,0,mid+24,2);
    if (bar==7 || bar==16 || last) put(19,0,74,4);
  }
  return score;
}
}  // namespace app::music
