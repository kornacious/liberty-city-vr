# VR hand assets

The hand geometry and base-color texture used to build these runtime assets
come from **Free Pack - VR Hands (Rigged)** by **PolyOne Studio** on Sketchfab:
<https://sketchfab.com/3d-models/free-pack-vr-hands-rigged-b3b8309e59c748e3956531c8f57dd233>

Used source assets:

- `Hands VR.fbx` (`SM_HandsVR_Male` rigged mesh)
- `T_VRHands_Base_color.png` (`4096x4096` base-color texture)

Modifications made for Liberty City VR:

- Authored a 3x3 VR hand pose grid (9 poses across grip and trigger in
  `{0.0, 0.5, 1.0}`, including a straight index pointing pose at `grip=1,
  trigger=0` and true skeletal half-curl poses at `0.5`) on the rig in Blender
  and baked them into the `UXRH` v2 runtime morph format (`BigHandLeft.uxrh`,
  `BigHandRight.uxrh`, 971 vertices / 1,662 triangles per hand) aligned to the
  canonical wrist-origin VR hand basis.
- Downscaled `T_VRHands_Base_color.png` to `1024x1024` (`BigHandsAlbedo.png`)
  and created a `512x512` warm-tinted variant (`ClaudeHandsAlbedo.png`) matched
  to Claude's GTA III skin tone.

**Free Pack - VR Hands (Rigged)** by **PolyOne Studio** is licensed under
[Creative Commons Attribution 4.0 International (CC BY 4.0)](https://creativecommons.org/licenses/by/4.0/).

*(The `UXRH` binary morph format was originally introduced for UltimateXR hand
assets; see `ULTIMATEXR_LICENSE.txt` for the historical UltimateXR MIT notice.)*
