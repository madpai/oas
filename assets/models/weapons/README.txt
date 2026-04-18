3D WEAPON VIEWMODELS — modding
================================

Drop GLB, OBJ, GLTF, IQM, or M3D files here to replace the 2D viewmodel
silhouettes with real 3D models. File names map to weapon slots:

    pistol.glb      (slot 1, pistol)
    shotgun.glb     (slot 2, shotgun)
    rocket.glb      (slot 3, rocket launcher)
    rail.glb        (slot 4, rail gun)
    slot4.glb ... slot7.glb   (future weapons, up to 8 total)

FILE PRIORITY: .glb > .obj > .gltf > .iqm > .m3d

WHERE TO GET FREE MODELS:
  - Kenney's Blaster Kit (CC0) — https://kenney.nl/assets/blaster-kit
    35 low-poly weapons in OBJ/GLB. Matches OAS's chunky aesthetic.
    Rename files to the slot names above and drop them in this folder.

  - Kenney's Weapon Pack (CC0) — https://kenney.nl/assets/weapon-pack
    More variety, same style.

  - OpenGameArt.org — https://opengameart.org/art-search?keys=weapon
    Filter by license (CC0 or CC-BY) and format (glTF/OBJ).

  - Quaketastic — https://quaketastic.com/
    Quake 3 era weapon models in MD3 format (not yet supported, needs
    conversion to GLB via Blender or similar).

POSITIONING: Models come at arbitrary scales and orientations. OAS has
a default per-slot transform (scale, offset from camera, yaw rotation)
in src/render.c (see VIEW_XFORMS array). If your model appears huge,
tiny, inside-out, or off-axis, edit those values and rebuild. Future
versions will let you override these per-asset via a .cfg file.

If no model file is found for a slot, the game falls back to the 2D
silhouette (pistol, shotgun, rocket launcher, or rail gun) which are
drawn procedurally with no asset needed.
