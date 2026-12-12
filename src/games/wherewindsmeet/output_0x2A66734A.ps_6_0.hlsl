// Output pass (no sharpening, point sampled, two targets): scene x 172 nits + UI (gamma 2.4 x 203 nits x HUD brightness) -> PQ or scRGB.
#include "./common.hlsli"

Texture2D<float4> SourcePoint0 : register(t0);

Texture2D<float4> tUIMap : register(t9);

cbuffer Batch : register(b0) {
  float3 cMaskColor : packoffset(c000.x);
  float cLocalRate : packoffset(c000.w);
  float2 cBlurCenterUV : packoffset(c001.x);
  float cGrayPercent : packoffset(c001.z);
  float cOldMoviePercent : packoffset(c001.w);
  float cGradingRate : packoffset(c002.x);
  float cBlurPercent : packoffset(c002.y);
  float cBlurIntensity : packoffset(c002.z);
  float cDiyLocalBlurPercent : packoffset(c002.w);
  float4 UVTransform : packoffset(c003.x);
  float4 cPlayerScreenRect : packoffset(c004.x);
  float4 cDiyLocalBlurParam : packoffset(c005.x);
  float4 cDiySickBlurParam : packoffset(c006.x);
  float3 cDiySickBlurColor : packoffset(c007.x);
  float cDiySickBlurPercent : packoffset(c007.w);
  float3 cVignettingColor : packoffset(c008.x);
  float cVignettingIntensity : packoffset(c008.w);
  float4 cScreenCrackUV : packoffset(c009.x);
  float4 cScreenCrackTime : packoffset(c010.x);
  float4 cDiyExposureEffectParam : packoffset(c011.x);
  float cScreenCrackSaturationScale : packoffset(c012.x);
  float cDiyExposureEffectPercent : packoffset(c012.y);
  float cSharpening : packoffset(c012.z);
  float cIsMainViewport : packoffset(c012.w);
  float cDiyDistortionIntensity : packoffset(c013.x);
  float cScreenCrackLuminanceScale : packoffset(c013.y);
  float cScreenCrackOffsetScale : packoffset(c013.z);
  float cVignettingPercent : packoffset(c013.w);
  float4 cInputRTSize : packoffset(c014.x);
  float cBrightnessAdjVal : packoffset(c015.x);
  float cHDRHUDBrightness : packoffset(c015.y);
  float cRCASDenoiseRate : packoffset(c015.z);
  float cColorLookupTableSize : packoffset(c015.w);
  float cOutputColorSpace : packoffset(c016.x);
  float cDiyUVShiftPercent : packoffset(c016.y);
  float4 cDiyUVShiftParam : packoffset(c017.x);
  float4 fsrCon0 : packoffset(c018.x);
  float4 fsrCon1 : packoffset(c019.x);
  float4 fsrCon2 : packoffset(c020.x);
  float4 fsrCon3 : packoffset(c021.x);
  float4 cGrayParam : packoffset(c022.x);
  float cMainViewPortScale : packoffset(c023.x);
  float cHDRScreenShotTonemappingMethod : packoffset(c023.y);
  float cWatermarkTilingX : packoffset(c023.z);
  float cWatermarkTilingY : packoffset(c023.w);
  float cTwoViewAffiliateMin : packoffset(c024.x);
  int cDebugFlag : packoffset(c024.y);
};

SamplerState SourcePoint0_Sampler : register(s0);

SamplerState sUIMapSampler : register(s9);

struct OutputSignature {
  float4 SV_Target : SV_Target;
  float4 SV_Target_1 : SV_Target1;
};

OutputSignature main(
  noperspective float4 SV_Position : SV_Position,
  linear float2 TEXCOORD : TEXCOORD
) {
  float4 SV_Target;
  float4 SV_Target_1;
  float4 _8 = SourcePoint0.Sample(SourcePoint0_Sampler, float2(TEXCOORD.x, TEXCOORD.y));
  float _13 = _8.x * 2.509999990463257f;
  float _14 = _8.y * 2.509999990463257f;
  float _15 = _8.z * 2.509999990463257f;
  float _16 = _13 + 0.029999999329447746f;
  float _17 = _14 + 0.029999999329447746f;
  float _18 = _15 + 0.029999999329447746f;
  float _19 = _16 * _8.x;
  float _20 = _17 * _8.y;
  float _21 = _18 * _8.z;
  float _22 = _8.x * 2.430000066757202f;
  float _23 = _8.y * 2.430000066757202f;
  float _24 = _8.z * 2.430000066757202f;
  float _25 = _22 + 0.5899999737739563f;
  float _26 = _23 + 0.5899999737739563f;
  float _27 = _24 + 0.5899999737739563f;
  float _28 = _25 * _8.x;
  float _29 = _26 * _8.y;
  float _30 = _27 * _8.z;
  float _31 = _28 + 0.14000000059604645f;
  float _32 = _29 + 0.14000000059604645f;
  float _33 = _30 + 0.14000000059604645f;
  float _34 = _19 / _31;
  float _35 = _20 / _32;
  float _36 = _21 / _33;
  float _37 = sqrt(_34);
  float _38 = sqrt(_35);
  float _39 = sqrt(_36);
  float _40 = _37 * _37;
  float _41 = _38 * _38;
  float _42 = _39 * _39;
  float _43 = _40 * 0.07434900104999542f;
  float _44 = _41 * 0.07434900104999542f;
  float _45 = _42 * 0.07434900104999542f;
  float _46 = 0.1750040054321289f - _43;
  float _47 = 0.1750040054321289f - _44;
  float _48 = 0.1750040054321289f - _45;
  float _49 = _46 * _40;
  float _50 = _47 * _41;
  float _51 = _48 * _42;
  float _52 = _49 + 0.07694999873638153f;
  float _53 = _50 + 0.07694999873638153f;
  float _54 = _51 + 0.07694999873638153f;
  float _55 = _52 * _40;
  float _56 = _53 * _41;
  float _57 = _54 * _42;
  float _58 = _40 * 0.6861609816551208f;
  float _59 = _41 * 0.6861609816551208f;
  float _60 = _42 * 0.6861609816551208f;
  float _61 = 0.6652340292930603f - _58;
  float _62 = 0.6652340292930603f - _59;
  float _63 = 0.6652340292930603f - _60;
  float _64 = _61 * _40;
  float _65 = _62 * _41;
  float _66 = _63 * _42;
  float _67 = _64 + 0.04553300142288208f;
  float _68 = _65 + 0.04553300142288208f;
  float _69 = _66 + 0.04553300142288208f;
  float _70 = _55 / _67;
  float _71 = _56 / _68;
  float _72 = _57 / _69;
  bool _75 = (cOutputColorSpace > 1.5f);
  float _158;
  float _159;
  float _160;
  if (!_75) {
    float _77 = _70 * 172.0f;
    float _78 = _71 * 172.0f;
    float _79 = _72 * 172.0f;
    float _82 = max(cHDRHUDBrightness, 0.5f);
    float _83 = min(_82, 2.0f);
    float _84 = _83 * 203.0f;
    float4 _85 = tUIMap.Sample(sUIMapSampler, float2(TEXCOORD.x, TEXCOORD.y));
    float _90 = log2(_85.x);
    float _91 = log2(_85.y);
    float _92 = log2(_85.z);
    float _93 = _90 * 2.4000000953674316f;
    float _94 = _91 * 2.4000000953674316f;
    float _95 = _92 * 2.4000000953674316f;
    float _96 = exp2(_93);
    float _97 = exp2(_94);
    float _98 = exp2(_95);
    float _99 = _96 * _84;
    float _100 = _97 * _84;
    float _101 = _98 * _84;
    float _102 = 1.0f - _85.w;
    float _103 = _77 * _102;
    float _104 = _78 * _102;
    float _105 = _79 * _102;
    float _106 = _99 + _103;
    float _107 = _100 + _104;
    float _108 = _101 + _105;
    bool _109 = (cOutputColorSpace > 0.5f);
    if (_109) {
      float _111 = _106 * 0.012500000186264515f;
      float _112 = _107 * 0.012500000186264515f;
      float _113 = _108 * 0.012500000186264515f;
      float _114 = dot(float3(1.6605099439620972f, -0.587710976600647f, -0.07280059903860092f), float3(_111, _112, _113));
      float _115 = dot(float3(-0.12456099689006805f, 1.1329599618911743f, -0.008399110287427902f), float3(_111, _112, _113));
      float _116 = dot(float3(-0.018167700618505478f, -0.1005610004067421f, 1.1187299489974976f), float3(_111, _112, _113));
      _158 = _114;
      _159 = _115;
      _160 = _116;
    } else {
      float _118 = _106 * 9.999999747378752e-05f;
      float _119 = _107 * 9.999999747378752e-05f;
      float _120 = _108 * 9.999999747378752e-05f;
      float _121 = log2(_118);
      float _122 = log2(_119);
      float _123 = log2(_120);
      float _124 = _121 * 0.1593017578125f;
      float _125 = _122 * 0.1593017578125f;
      float _126 = _123 * 0.1593017578125f;
      float _127 = exp2(_124);
      float _128 = exp2(_125);
      float _129 = exp2(_126);
      float _130 = _127 * 18.8515625f;
      float _131 = _128 * 18.8515625f;
      float _132 = _129 * 18.8515625f;
      float _133 = _130 + 0.8359375f;
      float _134 = _131 + 0.8359375f;
      float _135 = _132 + 0.8359375f;
      float _136 = _127 * 18.6875f;
      float _137 = _128 * 18.6875f;
      float _138 = _129 * 18.6875f;
      float _139 = _136 + 1.0f;
      float _140 = _137 + 1.0f;
      float _141 = _138 + 1.0f;
      float _142 = 1.0f / _139;
      float _143 = 1.0f / _140;
      float _144 = 1.0f / _141;
      float _145 = _142 * _133;
      float _146 = _143 * _134;
      float _147 = _144 * _135;
      float _148 = log2(_145);
      float _149 = log2(_146);
      float _150 = log2(_147);
      float _151 = _148 * 78.84375f;
      float _152 = _149 * 78.84375f;
      float _153 = _150 * 78.84375f;
      float _154 = exp2(_151);
      float _155 = exp2(_152);
      float _156 = exp2(_153);
      _158 = _154;
      _159 = _155;
      _160 = _156;
    }
  } else {
    _158 = _70;
    _159 = _71;
    _160 = _72;
  }
  // RenoDX: HDR output (common.hlsli). Vanilla keeps the round trip and 172 / 203 nits.
  if (!_75) {
    float4 ui_map = tUIMap.Sample(sUIMapSampler, float2(TEXCOORD.x, TEXCOORD.y));
    float3 composed = ComposeOutput(float3(_8.x, _8.y, _8.z), ui_map, cHDRHUDBrightness, cOutputColorSpace);
    _158 = composed.x;
    _159 = composed.y;
    _160 = composed.z;
  }
  float _163 = cIsMainViewport + _8.w;
  float _164 = saturate(_163);
  SV_Target.x = _158;
  SV_Target.y = _159;
  SV_Target.z = _160;
  SV_Target.w = _164;
  SV_Target_1.x = _158;
  SV_Target_1.y = _159;
  SV_Target_1.z = _160;
  SV_Target_1.w = _164;
  OutputSignature output_signature = { SV_Target, SV_Target_1 };
  return output_signature;
}
