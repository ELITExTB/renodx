// Ambient light pass: SH probe / GI lighting x the AO pass's mask (pow SHAOParam.w) x the GI AO, written
// as the ambient term and added to the light buffer afterwards (0x1CE1F0A0).
#include "./shared.h"

// Scene units of the debug view: bright enough to dominate the direct light that is added as well.
static const float AO_DEBUG_BRIGHTNESS = 4.f;

Texture2D<float4> tSampleGBufferB : register(t4);

Texture2D<float4> tSampleGBufferD : register(t1);

Texture2D<float4> tSampleGBufferE : register(t3);

Texture2D<float4> tGIAO : register(t8);

Texture2D<float4> tGTAO : register(t9);

cbuffer Global : register(b2) {
  float4 ViewProj[4] : packoffset(c000.x);
  float4 ShadowViewProjTexs0[4] : packoffset(c004.x);
  float4 ShadowViewProjTexs1[4] : packoffset(c008.x);
  float4 ShadowViewProjTexs2[4] : packoffset(c012.x);
  float4 CSMShadowBiases : packoffset(c016.x);
  float4 DiyLightingInfo : packoffset(c017.x);
  float4 CameraPos : packoffset(c018.x);
  float4 CameraInfo : packoffset(c019.x);
  float4 ScreenInfo : packoffset(c020.x);
  float4 ScreenColor : packoffset(c021.x);
  float4 FogInfo : packoffset(c022.x);
  float4 FogColor : packoffset(c023.x);
  float4 EnvInfo : packoffset(c024.x);
  float4 SunDirection : packoffset(c025.x);
  float4 SunColor : packoffset(c026.x);
  float4 AmbientColor : packoffset(c027.x);
  float4 ShadowColor : packoffset(c028.x);
  float4 ReflectionProbeBBMin : packoffset(c029.x);
  float4 ReflectionProbeBBMax : packoffset(c030.x);
  float4 Misc : packoffset(c031.x);
  float4 Misc2 : packoffset(c032.x);
  float4 Misc3 : packoffset(c033.x);
  float4 VolumetricFogParam : packoffset(c034.x);
  float4 VolumetricFogParam2 : packoffset(c035.x);
  float4 ShadowViewProjTexs3[4] : packoffset(c036.x);
  float4 VTParam0 : packoffset(c040.x);
  float4 VTParam1 : packoffset(c041.x);
  float4 VTParam2 : packoffset(c042.x);
  float4 VTViewpoint : packoffset(c043.x);
  float4 VTIndMapUVTransform : packoffset(c044.x);
  float4 SunFogColor : packoffset(c045.x);
  float4 WindParam : packoffset(c046.x);
  float4 LastWindParam : packoffset(c047.x);
  float4 ScreenMotionGray : packoffset(c048.x);
  float4 GIInfo : packoffset(c049.x);
  float4 SSRParam[4] : packoffset(c050.x);
  float4 LastViewProjTex[4] : packoffset(c054.x);
  float4 GlobalBurnParam : packoffset(c058.x);
  float4 CSMCacheIndexs : packoffset(c059.x);
  float4 AerialPerspectiveExt : packoffset(c060.x);
  float4 AerialPerspectiveMie : packoffset(c061.x);
  float4 AerialPerspectiveRay : packoffset(c062.x);
  float4 LastCameraPos : packoffset(c063.x);
  float4 SHAOParam : packoffset(c064.x);
  float4 SHSBParam : packoffset(c065.x);
  float4 SHSBParam2 : packoffset(c066.x);
  float4 SHGIParam : packoffset(c067.x);
  float4 SHGIParam2 : packoffset(c068.x);
  float4 TimeOfDayInfos : packoffset(c069.x);
  float4 UserData[4] : packoffset(c070.x);
  float4 ViewRotationProj[4] : packoffset(c074.x);
  float4 WorldProbeInfo : packoffset(c078.x);
  float4 LastPlayerPos : packoffset(c079.x);
  float4 HexEnvData[4] : packoffset(c080.x);
  float4 HexRenderOptionData[4] : packoffset(c084.x);
  float4 OriginSunDir : packoffset(c088.x);
};

cbuffer Batch : register(b0) {
  float4 World[3] : packoffset(c000.x);
  float4 cWBasisX : packoffset(c003.x);
  float4 cWBasisY : packoffset(c004.x);
  float4 cWBasisZ : packoffset(c005.x);
  float4 cLightData[4] : packoffset(c006.x);
  float3 cRectAxisZ : packoffset(c010.x);
  float cLightYScaleBelow1 : packoffset(c010.w);
  float3 cLightTangent : packoffset(c011.x);
  float cUnused : packoffset(c011.w);
  float3 cLightBitangent : packoffset(c012.x);
  float cDebugFlag : packoffset(c012.w);
  float4 cLastInvViewProjTex[4] : packoffset(c013.x);
  float4 cLastProjTex[4] : packoffset(c017.x);
  float4 cLastViewProjTex[4] : packoffset(c021.x);
  float4 preWBasisX : packoffset(c025.x);
  float4 preWBasisY : packoffset(c026.x);
  float4 preWBasisZ : packoffset(c027.x);
  float4 cSHCoefficients[7] : packoffset(c028.x);
  float4 cHexSHVolumeCustomData0 : packoffset(c035.x);
  float4 cHexSHVolumeCustomData1 : packoffset(c036.x);
  float4 cHiZRatio : packoffset(c037.x);
  float3 preCameraPos : packoffset(c038.x);
  float cRayMarchingLength : packoffset(c038.w);
  float4 PlayerPos : packoffset(c039.x);
  float4 cVirtualLitColor : packoffset(c040.x);
  float2 cSkinLightingScale : packoffset(c041.x);
  float cLightLength : packoffset(c041.z);
  float cSpecularIntensity : packoffset(c041.w);
  float4 cCloudSunColor : packoffset(c042.x);
  float4 cCloudAmbient : packoffset(c043.x);
  float4 cCloudLightingPhase : packoffset(c044.x);
  float4 SheltermapMinPos : packoffset(c045.x);
  float4 SheltermapMaxPos : packoffset(c046.x);
  float2 cCursorPos : packoffset(c047.x);
  float cDpiScale : packoffset(c047.z);
  float cCustomEnvMetal : packoffset(c047.w);
  float3 cWorldProbeInfo : packoffset(c048.x);
  float4 cHDRParam : packoffset(c049.x);
  float3 cIESWorldDir : packoffset(c050.x);
  float3 cIESTangent : packoffset(c051.x);
  float3 cIESBitangent : packoffset(c052.x);
  float cDynamicShadowFallbackScale : packoffset(c052.w);
  float4 CloudShadowParam : packoffset(c053.x);
  float4 CloudShadowUVScrolling : packoffset(c054.x);
  float4 CloudShadowRange : packoffset(c055.x);
  float3 cDominantSkyDir : packoffset(c056.x);
  float3 cDominantSpecLighting : packoffset(c057.x);
  float2 CloudShadowParamCPUOpt : packoffset(c058.x);
};

SamplerState sSampleGBufferB : register(s4);

SamplerState sSampleGBufferD : register(s1);

SamplerState sSampleGBufferE : register(s3);

SamplerState sGIAO : register(s8);

SamplerState sGTAO : register(s9);

float4 main(
  noperspective float4 SV_Position : SV_Position,
  linear float2 TEXCOORD : TEXCOORD
) : SV_Target {
  float4 SV_Target;
  float _18 = ScreenInfo.z * SV_Position.x;
  float _19 = ScreenInfo.w * SV_Position.y;
  float4 _20 = tSampleGBufferB.Sample(sSampleGBufferB, float2(_18, _19));
  float4 _25 = tSampleGBufferD.Sample(sSampleGBufferD, float2(_18, _19));
  float _30 = _25.w * 255.0f;
  float _31 = round(_30);
  int _32 = int(_31);
  int _33 = _32 & 31;
  int _34 = _32 & 192;
  bool _35 = (_33 == 7);
  bool _36 = (_33 == 17);
  bool _37 = _35 || _36;
  bool _38 = (_33 == 4);
  bool _39 = _38 || _37;
  bool _40 = (_33 == 18);
  bool _41 = _40 || _39;
  bool _42 = (_33 == 14);
  bool _43 = _42 || _41;
  float _98;
  float _99;
  float _100;
  float _114;
  float _183;
  float _184;
  float _185;
  float _304;
  float _305;
  float _306;
  float _313;
  float _314;
  float _315;
  if (_43) {
    float _45 = _25.x * 4.0f;
    float _46 = _25.y * 4.0f;
    float _47 = _45 + -2.0f;
    float _48 = _46 + -2.0f;
    float _49 = dot(float2(_47, _48), float2(_47, _48));
    float _50 = _49 * 0.25f;
    float _51 = 1.0f - _50;
    float _52 = saturate(_51);
    float _53 = sqrt(_52);
    float _54 = _53 * _47;
    float _55 = _53 * _48;
    float _56 = _49 * 0.5f;
    float _57 = 1.0f - _56;
    float _58 = dot(float3(_54, _57, _55), float3(_54, _57, _55));
    float _59 = rsqrt(_58);
    float _60 = _59 * _54;
    float _61 = _59 * _57;
    float _62 = _59 * _55;
    _98 = _60;
    _99 = _61;
    _100 = _62;
  } else {
    bool _64 = (_33 == 2);
    if (_64) {
      float _66 = _25.x * 4.0f;
      float _67 = _25.y * 4.0f;
      float _68 = _66 + -2.0f;
      float _69 = _67 + -2.0f;
      float _70 = dot(float2(_68, _69), float2(_68, _69));
      float _71 = _70 * 0.25f;
      float _72 = 1.0f - _71;
      float _73 = saturate(_72);
      float _74 = sqrt(_73);
      float _75 = _74 * _68;
      float _76 = _74 * _69;
      float _77 = _70 * 0.5f;
      float _78 = 1.0f - _77;
      float _79 = dot(float3(_75, _78, _76), float3(_75, _78, _76));
      float _80 = rsqrt(_79);
      float _81 = _80 * _75;
      float _82 = _80 * _76;
      float _83 = _78 * _80;
      float _84 = -0.0f - _83;
      _98 = _81;
      _99 = _84;
      _100 = _82;
    } else {
      float _86 = _25.x * 2.007874011993408f;
      float _87 = _25.y * 2.007874011993408f;
      float _88 = _25.z * 2.007874011993408f;
      float _89 = _86 + -1.0f;
      float _90 = _87 + -1.0f;
      float _91 = _88 + -1.0f;
      float _92 = dot(float3(_89, _90, _91), float3(_89, _90, _91));
      float _93 = rsqrt(_92);
      float _94 = _93 * _89;
      float _95 = _93 * _90;
      float _96 = _93 * _91;
      _98 = _94;
      _99 = _95;
      _100 = _96;
    }
  }
  bool _101 = (_33 == 9);
  bool _102 = (_33 == 12);
  bool _103 = _101 || _102;
  if (_103) {
    float _107 = Misc3.z * 0.5f;
    float _108 = _107 + 0.5f;
    float _109 = saturate(_108);
    float _110 = _109 * _20.w;
    float _111 = _110 + 1.0f;
    float _112 = _111 - _109;
    _114 = _112;
  } else {
    _114 = _20.w;
  }
  float4 _115 = tSampleGBufferE.Sample(sSampleGBufferE, float2(_18, _19));
  float _120 = _115.w * 255.0f;
  float _121 = round(_120);
  int _122 = int(_121);
  int _123 = _122 & 254;
  float _124 = float((int)(_123));
  float _125 = _124 * 0.003921568859368563f;
  bool _126 = (_33 == 2);
  bool _127 = _126 || _101;
  bool _128 = _35 || _127;
  int _129 = _32 & 23;
  bool _130 = (_129 == 4);
  bool _131 = _130 || _128;
  bool _132 = (_33 == 16);
  bool _133 = _132 || _131;
  bool _134 = (_33 == 13);
  bool _135 = _134 || _133;
  bool _136 = _40 || _135;
  bool _137 = (_33 == 11);
  float _138 = select(_137, 0.699999988079071f, _125);
  float _139 = select(_136, 0.0f, _138);
  float _140 = _139 * _115.x;
  float _141 = _139 * _115.y;
  float _142 = _139 * _115.z;
  float _143 = _115.x - _140;
  float _144 = _115.y - _141;
  float _145 = _115.z - _142;
  float4 _146 = tGTAO.SampleLevel(sGTAO, float2(_18, _19), 0.0f);
  float _150 = log2(_146.x);
  float _151 = _150 * SHAOParam.w;
  float _152 = exp2(_151);
  float4 _153 = tGIAO.Sample(sGIAO, float2(_18, _19));
  float _160 = GIInfo.x * _152;
  float _161 = _153.x * _153.x;
  float _162 = _161 * _160;
  float _163 = _153.y * _153.y;
  float _164 = _163 * _160;
  float _165 = _153.z * _153.z;
  float _166 = _165 * _160;
  float _167 = min(_114, _153.w);
  float _168 = _167 * _152;
  bool _169 = _126 || _35;
  if (_169) {
    float _171 = log2(_168);
    float _172 = _171 * 0.8799999952316284f;
    float _173 = _171 * 0.9549999833106995f;
    float _174 = _171 * 0.9610000252723694f;
    float _175 = exp2(_172);
    float _176 = exp2(_173);
    float _177 = exp2(_174);
    _183 = _175;
    _184 = _176;
    _185 = _177;
  } else {
    if (_134) {
      float _180 = _168 * 0.5f;
      float _181 = _180 + 0.5f;
      _183 = _181;
      _184 = _181;
      _185 = _181;
    } else {
      _183 = _168;
      _184 = _168;
      _185 = _168;
    }
  }
  float _186 = _183 * _20.x;
  float _187 = _184 * _20.y;
  float _188 = _185 * _20.z;
  bool _189 = (_34 == 64);
  float _190 = _183 * 0.5f;
  float _191 = select(_189, _190, _183);
  float _204 = (cSHCoefficients[1].z) * 0.306998074054718f;
  float _205 = (cSHCoefficients[1].x) * 0.306998074054718f;
  float _206 = (cSHCoefficients[1].y) * 0.306998074054718f;
  float _207 = (cSHCoefficients[3].z) * -0.6037628054618835f;
  float _208 = (cSHCoefficients[3].x) * -0.6037628054618835f;
  float _209 = (cSHCoefficients[3].y) * 0.6037628054618835f;
  float _210 = _207 - _204;
  float _211 = _208 - _205;
  float _212 = _209 + _206;
  float _213 = (cSHCoefficients[5].z) * 0.11256595700979233f;
  float _214 = (cSHCoefficients[5].x) * 0.11256595700979233f;
  float _215 = (cSHCoefficients[5].y) * 0.11256595700979233f;
  float _216 = _210 - _213;
  float _217 = _211 - _214;
  float _218 = _212 + _215;
  float _219 = dot(float3(_216, _217, _218), float3(_216, _217, _218));
  float _220 = rsqrt(_219);
  float _221 = _216 * _220;
  float _222 = _217 * _220;
  float _223 = _218 * _220;
  float _224 = _222 * 0.8580856919288635f;
  float _225 = _222 * -1.0233268737792969f;
  float _226 = _223 * 1.0233268737792969f;
  float _227 = _221 * -1.0233268737792969f;
  float _228 = _224 * _221;
  float _229 = _221 * _221;
  float _230 = _222 * _222;
  float _231 = _229 - _230;
  float _232 = _223 * -0.8580856919288635f;
  float _233 = _232 * _222;
  float _234 = _223 * _223;
  float _235 = _234 * 0.7431240081787109f;
  float _236 = _232 * _221;
  float _237 = _231 * 0.42904284596443176f;
  float _238 = _235 + -0.24770799279212952f;
  float _243 = (cSHCoefficients[0].x) * 0.8862269520759583f;
  float _244 = (cSHCoefficients[0].y) * 0.8862269520759583f;
  float _245 = (cSHCoefficients[0].z) * 0.8862269520759583f;
  float _247 = dot(float4((cSHCoefficients[1].x), (cSHCoefficients[1].y), (cSHCoefficients[1].z), (cSHCoefficients[1].w)), float4(_225, _226, _227, _228));
  float _249 = dot(float4((cSHCoefficients[3].x), (cSHCoefficients[3].y), (cSHCoefficients[3].z), (cSHCoefficients[3].w)), float4(_225, _226, _227, _228));
  float _251 = dot(float4((cSHCoefficients[5].x), (cSHCoefficients[5].y), (cSHCoefficients[5].z), (cSHCoefficients[5].w)), float4(_225, _226, _227, _228));
  float _257 = dot(float4((cSHCoefficients[2].x), (cSHCoefficients[2].y), (cSHCoefficients[2].z), (cSHCoefficients[2].w)), float4(_233, _238, _236, _237));
  float _263 = dot(float4((cSHCoefficients[4].x), (cSHCoefficients[4].y), (cSHCoefficients[4].z), (cSHCoefficients[4].w)), float4(_233, _238, _236, _237));
  float _269 = dot(float4((cSHCoefficients[6].x), (cSHCoefficients[6].y), (cSHCoefficients[6].z), (cSHCoefficients[6].w)), float4(_233, _238, _236, _237));
  float _270 = _243 + _247;
  float _271 = _270 + _257;
  float _272 = _249 + _244;
  float _273 = _272 + _263;
  float _274 = _251 + _245;
  float _275 = _274 + _269;
  float _276 = max(_271, 0.0f);
  float _277 = max(_273, 0.0f);
  float _278 = max(_275, 0.0f);
  float _279 = dot(float3(_98, _99, _100), float3(_221, _222, _223));
  float _280 = saturate(_279);
  float _283 = _191 * 3.1415927410125732f;
  float _284 = _283 * _280;
  float _285 = _284 * WorldProbeInfo.w;
  float _286 = _285 * _276;
  float _287 = _285 * _277;
  float _288 = _285 * _278;
  if (_134) {
    float _290 = _279 * 0.5f;
    float _291 = 1.0f - _290;
    float _292 = saturate(_291);
    float _293 = _191 * 1.5707963705062866f;
    float _294 = _293 * _276;
    float _295 = _294 * _292;
    float _296 = _295 * WorldProbeInfo.w;
    float _297 = _293 * _277;
    float _298 = _297 * _292;
    float _299 = _298 * WorldProbeInfo.w;
    float _300 = _293 * _278;
    float _301 = _300 * _292;
    float _302 = _301 * WorldProbeInfo.w;
    _304 = _296;
    _305 = _299;
    _306 = _302;
  } else {
    _304 = _286;
    _305 = _287;
    _306 = _288;
  }
  if (_189) {
    float _309 = (cSHCoefficients[0].w) * _304;
    float _310 = (cSHCoefficients[0].w) * _305;
    float _311 = (cSHCoefficients[0].w) * _306;
    _313 = _309;
    _314 = _310;
    _315 = _311;
  } else {
    _313 = _304;
    _314 = _305;
    _315 = _306;
  }
  float _316 = _313 + _162;
  float _317 = _316 * _143;
  float _318 = _317 + _186;
  float _319 = _314 + _164;
  float _320 = _319 * _144;
  float _321 = _320 + _187;
  float _322 = _315 + _166;
  float _323 = _322 * _145;
  float _324 = _323 + _188;
  // RenoDX: AO debug view, the AO pass's mask (vanilla GTAO or CORTAO) as the ambient light.
  if (CUSTOM_AO_DEBUG != 0.f) {
    return float4(_146.xxx * AO_DEBUG_BRIGHTNESS, 1.f);
  }
  SV_Target.x = _318;
  SV_Target.y = _321;
  SV_Target.z = _324;
  SV_Target.w = 0.0f;
  return SV_Target;
}
