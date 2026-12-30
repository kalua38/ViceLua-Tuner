#!/usr/bin/env python3
"""Pone nombre a los 108 ajustes gráficos del juego que ViceLua Tuner deja en su registro ("xom: all settings").

  lee_ajustes.py registro.log            los que no están como en la definición del juego
  lee_ajustes.py registro.log --todos    todos

Nombres, lugares y valores de la definición: ViceFX (native/m3b3/gfxset_rows.h, juego 01.002.001, GPL-3.0). En 01.003.001 los 12 que ViceLua Tuner
ya usaba están en el mismo sitio. "reinicio": según ps5-fgng, el juego solo aplica ese ajuste al reconstruir sus imágenes."""
import re
import struct
import sys

REINICIO = {0x1c, 0x40, 0x44, 0x4c, 0x50, 0x54, 0x5c, 0x64, 0x68, 0x70, 0x74, 0x78, 0xb0, 0xb4, 0x118, 0x124, 0x140, 0x144, 0x158, 0x168, 0x16c, 0x18c, 0x190, 0x194, 0x198, 0x1a8, 0x1ac, 0x1b0, 0x1ec, 0x1f0, 0x1f4, 0x1f8, 0x1fc, 0x200, 0x208}
FILAS = [
    ("Hdr", 3124, "BOOL", "1"),
    ("HdrIntensity", 3128, "UINT", "50"),
    ("HdrPeakBrightnessUIDefaultNits", 3132, "UINT", "600"),
    ("HdrPeakBrightnessGameDefaultNits", 3136, "UINT", "1000"),
    ("HdrPeakBrightnessManuallyChanged", 3140, "BOOL", "0"),
    ("HdrPeakBrightness", 3144, "UINT", "1000"),
    ("HdrBlackLevels", 3148, "UINT", "50"),
    ("HdrFilmicMode", 3152, "BOOL", "1"),
    ("Gamma", 3156, "UINT", "15"),
    ("AmbientLightingQuality", 3160, "UINT", "1"),
    ("AnisotropicFiltering", 3164, "UINT", "0"),
    ("DesiredFPS", 3168, "UINT", "30"),
    ("DirectionalShadowQuality", 3172, "UINT", "0"),
    ("FsrQuality", 3176, "UINT", "0"),
    ("GlobalIlluminationQuality", 3180, "UINT", "0"),
    ("GraphicsQualityPreset", 3184, "FLOAT", "0"),
    ("HairQuality", 3188, "UINT", "0"),
    ("LightingQuality", 3192, "UINT", "0"),
    ("LocalShadowQuality", 3196, "UINT", "0"),
    ("MirrorQuality", 3200, "UINT", "0"),
    ("ParticleQuality", 3204, "UINT", "0"),
    ("ReflectionQuality", 3208, "UINT", "0"),
    ("SubsurfaceScatterQuality", 3212, "UINT", "1"),
    ("Taa", 3216, "UINT", "1"),
    ("Tessellation", 3220, "UINT", "0"),
    ("TextureQuality", 3224, "UINT", "0"),
    ("VolumetricsQuality", 3228, "UINT", "0"),
    ("WaterQuality", 3232, "UINT", "0"),
    ("AsyncComputeEnabled", 3252, "BOOL", "1"),
    ("AlphaTransmission", 3256, "UINT", "2"),
    ("BvhQuality", 3260, "UINT", "0"),
    ("DamageModelsEnabled", 3264, "BOOL", "1"),
    ("DecalQuality", 3268, "UINT", "2"),
    ("DecorationResolutionShift", 3272, "INT", "1"),
    ("DeepsurfaceQuality", 3276, "UINT", "2"),
    ("DirectionalScreenSpaceShadowQuality", 3280, "FLOAT", "0"),
    ("FsrSharpen", 3284, "FLOAT", "0.2"),
    ("FurDisplayQuality", 3288, "UINT", "1"),
    ("GrassLod", 3292, "FLOAT", "1"),
    ("HairGpuMemoryBudget", 3296, "UINT", "0"),
    ("HairSimulationQuality", 3300, "UINT", "0"),
    ("LodScale", 3304, "FLOAT", "1"),
    ("TexLodScale_Global", 3308, "FLOAT", "1"),
    ("TexLodScale_Mat_High", 3312, "FLOAT", "0.25"),
    ("TexLodScale_Mat_Med", 3316, "FLOAT", "0.5"),
    ("TexLodScale_Mat_Low", 3320, "FLOAT", "1"),
    ("TexLodScale_Buildings", 3324, "FLOAT", "1"),
    ("TexLodScale_Objects", 3328, "FLOAT", "1"),
    ("TexLodScale_HD", 3332, "FLOAT", "1"),
    ("TexLodScale_OrphanHD", 3336, "FLOAT", "1"),
    ("TexLodScale_LOD", 3340, "FLOAT", "2"),
    ("TexLodScale_SLOD1", 3344, "FLOAT", "4"),
    ("TexLodScale_SLOD2", 3348, "FLOAT", "8"),
    ("TexLodScale_SLOD3", 3352, "FLOAT", "16"),
    ("TexLodScale_SLOD4", 3356, "FLOAT", "32"),
    ("SmallCullThreshold", 3360, "FLOAT", "1"),
    ("MaxTexUpgradesPerFrame", 3364, "INT", "5"),
    ("TextureStreamingQuality", 3368, "UINT", "3"),
    ("LensFlaresScreenResDivExponent", 3372, "INT", "2"),
    ("MotionBlur", 3376, "BOOL", "1"),
    ("MotionBlurLimit", 3380, "FLOAT", "16"),
    ("MotionBlurScale", 3384, "FLOAT", "1"),
    ("ParticleLightingQuality", 3388, "UINT", "0"),
    ("PedMaxTextureQuality", 3392, "UINT", "3"),
    ("PedPropMaxTextureQuality", 3396, "UINT", "3"),
    ("pOMQuality", 3400, "UINT", "1"),
    ("RtDirectionalShadows", 3404, "UINT", "0"),
    ("RtLocalShadows", 3408, "UINT", "0"),
    ("RtLODLightShadows", 3412, "BOOL", "0"),
    ("RtDynamicShadows", 3413, "BOOL", "1"),
    ("ScalingMode", 3416, "UINT", "0"),
    ("ScatteringVolumeQuality", 3420, "UINT", "1"),
    ("ShadowAlphaShadowQuality", 3424, "UINT", "0"),
    ("ShadowAlphaTintedShadows", 3428, "BOOL", "0"),
    ("ShadowGrassShadows", 3432, "UINT", "1"),
    ("ShadowLongShadows", 3436, "BOOL", "0"),
    ("ShadowParticleShadows", 3437, "BOOL", "0"),
    ("ShadowSoftShadows", 3440, "UINT", "0"),
    ("SharpenEnabled", 3444, "BOOL", "1"),
    ("SharpenIntensity", 3448, "FLOAT", "1"),
    ("SsroSampleCount", 3452, "INT", "2"),
    ("TerrainQuality", 3456, "UINT", "0"),
    ("TerrainShadowQuality", 3460, "UINT", "1"),
    ("TransferQueuesEnabled", 3464, "BOOL", "1"),
    ("TreeQuality", 3468, "UINT", "0"),
    ("TreeTessellationEnabled", 3472, "BOOL", "0"),
    ("ImposterQuality", 3476, "UINT", "1"),
    ("VehicleLodBias", 3480, "FLOAT", "0"),
    ("VehicleMaxTextureQuality", 3484, "UINT", "1"),
    ("VehicleHDCount", 3488, "INT", "0"),
    ("VolumetricsLightingQuality", 3492, "UINT", "1"),
    ("VolumetricsRaymarchQuality", 3496, "UINT", "1"),
    ("VolumetricsRaymarchResolutionUnclamped", 3500, "BOOL", "0"),
    ("WaterLightingQuality", 3504, "UINT", "0"),
    ("WaterReflectionResX", 3508, "INT", "1024"),
    ("WaterReflectionResY", 3512, "INT", "512"),
    ("WaterReflectionSSR", 3516, "BOOL", "1"),
    ("WaterReflectionQuality", 3520, "UINT", "1"),
    ("WaterRefractionQuality", 3524, "UINT", "1"),
    ("WaterSimulationQuality", 3528, "UINT", "2"),
    ("WaterSurfaceWaveSimQuality", 3532, "UINT", "2"),
    ("WaterTessellationQuality", 3536, "UINT", "2"),
    ("WeaponMaxTextureQuality", 3540, "UINT", "1"),
    ("WorldHeightShadowQuality", 3544, "FLOAT", "0"),
    ("MapMSAA", 3548, "BOOL", "0"),
    ("VrsEnabled", 3549, "BOOL", "0"),
    ("TimecycleQuality", 3552, "UINT", "1"),
    ("ManualMipBias", 3556, "FLOAT", "0"),
]


def main():
    todos = "--todos" in sys.argv
    a = [x for x in sys.argv[1:] if x[0] != "-"]
    if len(a) != 1:
        sys.exit(__doc__)
    b = bytearray(0xde8)
    visto = 0
    for m in re.finditer(r"xom: all settings \+0x([0-9a-f]+) ([0-9a-f]+)", open(a[0], errors="replace").read()):
        o, d = int(m[1], 16), bytes.fromhex(m[2])
        b[o:o + len(d)] = d
        visto |= 1 << (o - 0xc34) // 112
    if visto != 15:
        sys.exit("Ese registro no tiene los ajustes completos.")
    for n, o, t, d in FILAS:
        v = b[o] if t == "BOOL" else struct.unpack_from({"INT": "<i", "UINT": "<I", "FLOAT": "<f"}[t], b, o)[0]
        if todos or abs(float(v) - float(d)) > 1e-6:
            print("%-42s %-10s (definición %s)%s" % (n, "%g" % v, d, "  reinicio" if o - 0xc18 in REINICIO else ""))


if __name__ == "__main__":
    main()
