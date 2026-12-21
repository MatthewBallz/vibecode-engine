# Poly Haven models (CC0)

All models in this folder come from [Poly Haven](https://polyhaven.com) and are
released under the **CC0 1.0 Universal** public-domain dedication
(<https://creativecommons.org/publicdomain/zero/1.0/>). No attribution is
required; the credits below are provided as a courtesy.

| Folder | Model | Author | Source |
|---|---|---|---|
| `gothic_statue/` | Gothic Statue | Benny Weimer | <https://polyhaven.com/a/gothic_statue> |
| `marble_bust_01/` | Marble Bust 01 | Rico Cilliers | <https://polyhaven.com/a/marble_bust_01> |
| `horse_statue_01/` | Horse Statue 01 | Rico Cilliers | <https://polyhaven.com/a/horse_statue_01> |
| `Camera_01/` | Camera 01 | Rajil Jose Macatangay | <https://polyhaven.com/a/Camera_01> |
| `potted_plant_01/` | Potted Plant 01 | Rico Cilliers | <https://polyhaven.com/a/potted_plant_01> |
| `potted_plant_02/` | Potted Plant 02 | Rico Cilliers | <https://polyhaven.com/a/potted_plant_02> |

Each folder holds the 2K glTF (`<id>_2k.gltf`), its binary buffer
(`<id>.bin`) and the 2K texture maps kept on disk (`textures/`). The demo loads
the glTF with the engine's own loader (`src/GltfLoader.cpp`); only the base
colour maps are uploaded, the normal/roughness/ARM maps are left untouched for
reference.

## Modifications

- **`potted_plant_01` / `potted_plant_02`**: Poly Haven ships the leaf cut-out
  as two separate maps (`*_leaves_diff_2k.jpg` RGB and
  `*_leaves_alpha_2k.jpg` grayscale). They were combined into
  `textures/*_leaves_diff_2k_rgba.png` (RGBA, leaf colour bled into transparent
  texels to avoid dark mip fringes) and the glTF material's base colour texture
  URI was pointed at the RGBA PNG with `alphaMode: "MASK"`, `alphaCutoff: 0.5`.
- **`Camera_01`**: the optional `KHR_materials_transmission` extension on the
  lens material is listed in `extensionsUsed` only; the lens renders opaque.
