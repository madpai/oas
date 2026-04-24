#include "render.h"
#include "log.h"
#include "game.h"
#include "map.h"
#include "weapons.h"
#include "settings.h"
#include "script.h"

#include "rlgl.h"

/* Procedural textures: no external assets required. The game runs out of the box. */
static Texture2D tex_wall;
static Texture2D tex_floor;
static Texture2D tex_ceiling;
static Texture2D tex_muzzle;
static bool tex_ready = false;

/* Viewmodel PNG textures (optional, loaded lazily) */
#define MAX_VIEW_TEX 8
static Texture2D g_view_tex[MAX_VIEW_TEX];
static bool      g_view_tex_loaded[MAX_VIEW_TEX];
static bool      g_view_tex_checked[MAX_VIEW_TEX];

/* Viewmodel 3D models (optional, loaded lazily).
 * If a GLB/OBJ exists in assets/models/weapons/, we render it as a proper
 * 3D first-person model attached to the camera. Otherwise falls back to
 * the PNG texture (if any), otherwise the procedural silhouette. */
#define MAX_VIEW_MODELS 8
static Model     g_view_model[MAX_VIEW_MODELS];
static bool      g_view_model_loaded[MAX_VIEW_MODELS];
static bool      g_view_model_checked[MAX_VIEW_MODELS];

/* Custom player models — loaded lazily per slot, path-keyed for invalidation.
 * Modders/scripts drop GLB/OBJ at any path and set it via script_get_player_model. */
static Model  g_player_model[OAS_MAX_PLAYERS];
static bool   g_player_model_loaded[OAS_MAX_PLAYERS];
static char   g_player_model_path[OAS_MAX_PLAYERS][256];

/* Distance fog: exponential-squared, wraps world+entity draws but not viewmodel. */
static const char* FOG_VS =
    "#version 330\n"
    "in vec3 vertexPosition;\n"
    "in vec2 vertexTexCoord;\n"
    "in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "out vec2 fragTexCoord;\n"
    "out vec4 fragColor;\n"
    "out float fragDist;\n"
    "void main() {\n"
    "    vec4 clip   = mvp * vec4(vertexPosition, 1.0);\n"
    "    gl_Position = clip;\n"
    "    fragTexCoord = vertexTexCoord;\n"
    "    fragColor    = vertexColor;\n"
    "    fragDist     = clip.w;\n"  /* eye-space depth; correct for perspective */
    "}\n";

static const char* FOG_FS =
    "#version 330\n"
    "in vec2  fragTexCoord;\n"
    "in vec4  fragColor;\n"
    "in float fragDist;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec4  colDiffuse;\n"
    "uniform float fogDensity;\n"
    "uniform vec4  fogColor;\n"
    "out vec4 finalColor;\n"
    "void main() {\n"
    "    vec4  base = texture(texture0, fragTexCoord) * colDiffuse * fragColor;\n"
    "    float fog  = 1.0 - exp(-fogDensity * fogDensity * fragDist * fragDist);\n"
    "    fog = clamp(fog, 0.0, 1.0);\n"
    "    finalColor = vec4(mix(base.rgb, fogColor.rgb, fog), base.a);\n"
    "}\n";

static Shader g_fog_shader;
static int    g_fog_loc_density;
static int    g_fog_loc_color;
static bool   g_fog_ready = false;

/* Deterministic pixel hash — cheap per-pixel pseudo-noise, no state. */
static uint32_t px_hash(int x, int y) {
    uint32_t h = (uint32_t)(x * 2246822519u) ^ (uint32_t)(y * 3266489917u);
    h ^= h >> 13; h *= 0x85ebca6bu; h ^= h >> 15;
    return h;
}

static void finish_tex(Texture2D* t) {
    GenTextureMipmaps(t);
    SetTextureFilter(*t, TEXTURE_FILTER_ANISOTROPIC_16X);
    SetTextureWrap(*t, TEXTURE_WRAP_REPEAT);
}

/* Quake-style dark stone/metal panel walls.
 * 256×256, repeats once per 2m wall face.
 * 64px panel grid with 2px seams, rivet dots at corners, value-noise grunge. */
static Texture2D gen_wall_tex(int w, int h) {
    const int PANEL = 64, SEAM = 2, RR = 3;
    Image img = GenImageColor(w, h, (Color){50, 54, 66, 255});
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int px = x % PANEL, py = y % PANEL;
            bool sx = (px < SEAM || px >= PANEL - SEAM);
            bool sy = (py < SEAM || py >= PANEL - SEAM);
            if (sx || sy) {
                ImageDrawPixel(&img, x, y, (Color){16, 18, 24, 255});
                continue;
            }
            /* Rivet dots near each corner — blue-metallic highlight */
            int cx[4] = { SEAM+RR+1, PANEL-SEAM-RR-2, SEAM+RR+1, PANEL-SEAM-RR-2 };
            int cy[4] = { SEAM+RR+1, SEAM+RR+1, PANEL-SEAM-RR-2, PANEL-SEAM-RR-2 };
            bool rivet = false;
            for (int k = 0; k < 4; k++) {
                int ddx = px - cx[k], ddy = py - cy[k];
                if (ddx*ddx + ddy*ddy <= RR*RR) { rivet = true; break; }
            }
            if (rivet) {
                ImageDrawPixel(&img, x, y, (Color){85, 95, 118, 255});
                continue;
            }
            /* Per-pixel fine noise */
            uint32_t hv = px_hash(x, y);
            int var = (int)((hv & 0x3F) - 32);
            /* Coarse grunge patch */
            uint32_t grunge = px_hash(x >> 4, y >> 4);
            int gd = (grunge & 0xFF) < 55 ? -18 : (grunge & 0xFF) < 95 ? -8 : 0;
            /* Inner bevel */
            int ed = px < SEAM+4 ? px-SEAM : px >= PANEL-SEAM-4 ? PANEL-SEAM-1-px :
                     py < SEAM+4 ? py-SEAM : py >= PANEL-SEAM-4 ? PANEL-SEAM-1-py : 99;
            int bevel = ed < 4 ? (4-ed)*5 : 0;
            int r = 50 + var/2 + gd - bevel;
            int g = 54 + var/2 + gd - bevel;
            int b = 66 + var/2 + gd - bevel;
            r = r < 0 ? 0 : r > 255 ? 255 : r;
            g = g < 0 ? 0 : g > 255 ? 255 : g;
            b = b < 0 ? 0 : b > 255 ? 255 : b;
            ImageDrawPixel(&img, x, y, (Color){r, g, b, 255});
        }
    }
    Texture2D t = LoadTextureFromImage(img); UnloadImage(img);
    finish_tex(&t); return t;
}

/* Industrial metal floor plates — Half-Life grungy grating look.
 * 256×256. 32px large plates with 8px sub-grating, rust spots, worn centers. */
static Texture2D gen_floor_tex(int w, int h) {
    const int PLATE = 32, GRATE = 8;
    Image img = GenImageColor(w, h, (Color){32, 35, 42, 255});
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int px = x % PLATE, py = y % PLATE;
            bool plate_seam = (px == 0 || py == 0);
            bool grate_seam = !plate_seam && (px % GRATE == 0 || py % GRATE == 0);
            uint32_t hv  = px_hash(x, y);
            uint32_t plv = px_hash(x / PLATE, y / PLATE);
            int var  = (int)((hv  & 0x1F) - 16);
            int pvar = (int)((plv & 0x0F) - 8);
            int r, g, b;
            if (plate_seam) {
                r = 58 + var/3; g = 62 + var/3; b = 72 + var/3;
            } else if (grate_seam) {
                r = 18 + var/4; g = 20 + var/4; b = 26 + var/4;
            } else {
                r = 32 + var/2 + pvar; g = 35 + var/2 + pvar; b = 42 + var/2 + pvar;
                /* Chemical-stain spot — greenish-black */
                uint32_t rust = px_hash(x >> 2, y >> 2);
                if ((rust & 0xFF) < 20) { r -= 4; g += 6; b -= 2; }
                /* Worn center highlight per plate */
                int cdx = px - PLATE/2, cdy = py - PLATE/2;
                float cd = sqrtf((float)(cdx*cdx + cdy*cdy));
                if (cd < PLATE * 0.30f) { int s = (int)(4*(1.0f - cd/(PLATE*0.30f))); r+=s; g+=s; b+=s; }
            }
            r = r < 0 ? 0 : r > 255 ? 255 : r;
            g = g < 0 ? 0 : g > 255 ? 255 : g;
            b = b < 0 ? 0 : b > 255 ? 255 : b;
            ImageDrawPixel(&img, x, y, (Color){r, g, b, 255});
        }
    }
    Texture2D t = LoadTextureFromImage(img); UnloadImage(img);
    finish_tex(&t); return t;
}

/* Dark sci-fi tech-panel ceiling — Quake/HL industrial underground look.
 * 128×128. 32px panels with blue-gray seams, every-4th-column light strip,
 * screw dots at corners. */
static Texture2D gen_ceiling_tex(int w, int h) {
    const int PANEL = 32;
    Image img = GenImageColor(w, h, (Color){14, 16, 24, 255});
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int px = x % PANEL, py = y % PANEL;
            bool seam = (px == 0 || py == 0);
            int pcol = (x / PANEL) % 4;
            uint32_t hv = px_hash(x, y);
            int var = (int)((hv & 0x0F) - 8);
            int r, g, b;
            if (seam) {
                r = 32 + var/2; g = 38 + var/2; b = 55 + var/2;
            } else {
                r = 14 + var; g = 16 + var; b = 24 + var;
                if (pcol == 0) { r += 6; g += 18; b += 32; } /* cyan-tinted light strip */
                /* Screw dots near corners */
                int dx1=px-4, dy1=py-4, dx2=px-(PANEL-4), dy2=py-(PANEL-4);
                if (dx1*dx1+dy1*dy1 < 6 || dx2*dx2+dy2*dy2 < 6 ||
                    (px-4)*(px-4)+(py-(PANEL-4))*(py-(PANEL-4)) < 6 ||
                    (px-(PANEL-4))*(px-(PANEL-4))+(py-4)*(py-4) < 6)
                    { r=34; g=40; b=56; }
            }
            r = r < 0 ? 0 : r > 255 ? 255 : r;
            g = g < 0 ? 0 : g > 255 ? 255 : g;
            b = b < 0 ? 0 : b > 255 ? 255 : b;
            ImageDrawPixel(&img, x, y, (Color){r, g, b, 255});
        }
    }
    Texture2D t = LoadTextureFromImage(img); UnloadImage(img);
    finish_tex(&t); return t;
}

static Texture2D gen_muzzle_tex(void) {
    Image img = GenImageColor(64, 64, BLANK);
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            float dx = x - 32.0f, dy = y - 32.0f;
            float d = sqrtf(dx*dx + dy*dy);
            if (d < 30.0f) {
                float a = 1.0f - d / 30.0f;
                Color c = (Color){ 255, (unsigned char)(200 + (int)(55*a)),
                                   (unsigned char)(80*a), (unsigned char)(255*a) };
                ImageDrawPixel(&img, x, y, c);
            }
        }
    }
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    return t;
}

void render_init(void) {
    tex_wall    = gen_wall_tex(256, 256);
    tex_floor   = gen_floor_tex(256, 256);
    tex_ceiling = gen_ceiling_tex(128, 128);
    tex_muzzle  = gen_muzzle_tex();
    tex_ready = true;

    g_fog_shader = LoadShaderFromMemory(FOG_VS, FOG_FS);
    if (g_fog_shader.id > 0) {
        g_fog_loc_density = GetShaderLocation(g_fog_shader, "fogDensity");
        g_fog_loc_color   = GetShaderLocation(g_fog_shader, "fogColor");
        g_fog_ready = true;
    }
}

void render_shutdown(void) {
    if (!tex_ready) return;
    UnloadTexture(tex_wall);
    UnloadTexture(tex_floor);
    UnloadTexture(tex_ceiling);
    UnloadTexture(tex_muzzle);
    for (int i = 0; i < MAX_VIEW_TEX; i++) {
        if (g_view_tex_loaded[i]) {
            UnloadTexture(g_view_tex[i]);
            g_view_tex_loaded[i] = false;
        }
        g_view_tex_checked[i] = false;
    }
    for (int i = 0; i < MAX_VIEW_MODELS; i++) {
        if (g_view_model_loaded[i]) {
            UnloadModel(g_view_model[i]);
            g_view_model_loaded[i] = false;
        }
        g_view_model_checked[i] = false;
    }
    for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
        if (g_player_model_loaded[i]) {
            UnloadModel(g_player_model[i]);
            g_player_model_loaded[i] = false;
            g_player_model_path[i][0] = '\0';
        }
    }
    if (g_fog_ready) { UnloadShader(g_fog_shader); g_fog_ready = false; }
    tex_ready = false;
}

static Camera3D build_camera(const OasEntity* p, float cam_shake) {
    Camera3D cam = {0};
    float eye_h = (p->flags & EF_CROUCHING) ? OAS_CROUCH_HEIGHT * 0.82f : OAS_EYE_HEIGHT;
    Vector3 eye = Vector3Add(p->pos, (Vector3){0, eye_h, 0});
    if (cam_shake > 0.0f) {
        eye.x += ((float)GetRandomValue(-100, 100) / 1000.0f) * cam_shake;
        eye.y += ((float)GetRandomValue(-100, 100) / 1000.0f) * cam_shake;
    }
    cam.position = eye;
    float cy = cosf(p->yaw),   sy = sinf(p->yaw);
    float cp = cosf(p->pitch), sp = sinf(p->pitch);
    Vector3 fwd = { -sy * cp, sp, -cy * cp };
    cam.target = Vector3Add(eye, fwd);
    cam.up = (Vector3){0, 1, 0};
    cam.fovy = g_settings.fov;
    cam.projection = CAMERA_PERSPECTIVE;
    return cam;
}

/* Directional face lighting — simulates a top-down ambient light source.
 * N/S faces (±Z) are darkest; E/W faces (±X) are mid; top is brightest.
 * Gives walls depth without any real lighting pass. */
static inline Color shade_col(Color c, float f) {
    return (Color){
        (unsigned char)((float)c.r * f),
        (unsigned char)((float)c.g * f),
        (unsigned char)((float)c.b * f),
        c.a
    };
}

/* Draw a textured cube by 6 textured quads with directional face shading.
 * raylib's DrawCubeTexture is deprecated in newer versions. */
static void draw_textured_cube(Texture2D t, Vector3 center, float w, float h, float d, Color tint) {
    float x = center.x, y = center.y, z = center.z;
    float hw = w * 0.5f, hh = h * 0.5f, hd = d * 0.5f;
    /* Per-face brightness — deeper shadows for Doom-style underground feel.
     * top=0.88, E/W=0.65, N/S=0.48, bottom=0.24 */
    Color cns  = shade_col(tint, 0.48f);  /* north/south — deep shadow */
    Color cew  = shade_col(tint, 0.65f);  /* east/west */
    Color ctop = shade_col(tint, 0.88f);  /* top: nearly full */
    Color cbot = shade_col(tint, 0.24f);  /* bottom: near-black */
    rlSetTexture(t.id);
    rlBegin(RL_QUADS);
      /* +Z face (south) */
      rlColor4ub(cns.r,  cns.g,  cns.b,  cns.a);
      rlNormal3f(0, 0, 1);
      rlTexCoord2f(0,0); rlVertex3f(x-hw, y-hh, z+hd);
      rlTexCoord2f(1,0); rlVertex3f(x+hw, y-hh, z+hd);
      rlTexCoord2f(1,1); rlVertex3f(x+hw, y+hh, z+hd);
      rlTexCoord2f(0,1); rlVertex3f(x-hw, y+hh, z+hd);
      /* -Z face (north) */
      rlColor4ub(cns.r,  cns.g,  cns.b,  cns.a);
      rlNormal3f(0, 0, -1);
      rlTexCoord2f(1,0); rlVertex3f(x-hw, y-hh, z-hd);
      rlTexCoord2f(1,1); rlVertex3f(x-hw, y+hh, z-hd);
      rlTexCoord2f(0,1); rlVertex3f(x+hw, y+hh, z-hd);
      rlTexCoord2f(0,0); rlVertex3f(x+hw, y-hh, z-hd);
      /* +X face (east) */
      rlColor4ub(cew.r,  cew.g,  cew.b,  cew.a);
      rlNormal3f(1, 0, 0);
      rlTexCoord2f(1,0); rlVertex3f(x+hw, y-hh, z-hd);
      rlTexCoord2f(1,1); rlVertex3f(x+hw, y+hh, z-hd);
      rlTexCoord2f(0,1); rlVertex3f(x+hw, y+hh, z+hd);
      rlTexCoord2f(0,0); rlVertex3f(x+hw, y-hh, z+hd);
      /* -X face (west) */
      rlColor4ub(cew.r,  cew.g,  cew.b,  cew.a);
      rlNormal3f(-1, 0, 0);
      rlTexCoord2f(0,0); rlVertex3f(x-hw, y-hh, z-hd);
      rlTexCoord2f(1,0); rlVertex3f(x-hw, y-hh, z+hd);
      rlTexCoord2f(1,1); rlVertex3f(x-hw, y+hh, z+hd);
      rlTexCoord2f(0,1); rlVertex3f(x-hw, y+hh, z-hd);
      /* +Y face (top) */
      rlColor4ub(ctop.r, ctop.g, ctop.b, ctop.a);
      rlNormal3f(0, 1, 0);
      rlTexCoord2f(0,1); rlVertex3f(x-hw, y+hh, z-hd);
      rlTexCoord2f(0,0); rlVertex3f(x-hw, y+hh, z+hd);
      rlTexCoord2f(1,0); rlVertex3f(x+hw, y+hh, z+hd);
      rlTexCoord2f(1,1); rlVertex3f(x+hw, y+hh, z-hd);
      /* -Y face (bottom) */
      rlColor4ub(cbot.r, cbot.g, cbot.b, cbot.a);
      rlNormal3f(0, -1, 0);
      rlTexCoord2f(0,0); rlVertex3f(x-hw, y-hh, z-hd);
      rlTexCoord2f(1,0); rlVertex3f(x+hw, y-hh, z-hd);
      rlTexCoord2f(1,1); rlVertex3f(x+hw, y-hh, z+hd);
      rlTexCoord2f(0,1); rlVertex3f(x-hw, y-hh, z+hd);
    rlEnd();
    rlSetTexture(0);
}

/* Draw a textured horizontal quad.  UVs are derived from world X/Z so tiles
 * are seamless across cell boundaries.  tile_scale = world units per texture
 * repeat (1.0 = one texture repeat per metre). */
static void draw_floor_quad(Texture2D t, float x0, float x1, float y,
                             float z0, float z1, float tile_scale, Color tint) {
    float u0 = x0 / tile_scale, u1 = x1 / tile_scale;
    float v0 = z0 / tile_scale, v1 = z1 / tile_scale;
    rlSetTexture(t.id);
    rlBegin(RL_QUADS);
      rlColor4ub(tint.r, tint.g, tint.b, tint.a);
      rlNormal3f(0, 1, 0);
      rlTexCoord2f(u0, v0); rlVertex3f(x0, y, z0);
      rlTexCoord2f(u0, v1); rlVertex3f(x0, y, z1);
      rlTexCoord2f(u1, v1); rlVertex3f(x1, y, z1);
      rlTexCoord2f(u1, v0); rlVertex3f(x1, y, z0);
    rlEnd();
    rlSetTexture(0);
}

/* Ramp floor: each corner can have a different Y. Order: (x0,z0),(x0,z1),(x1,z1),(x1,z0). */
static void draw_ramp_quad(Texture2D t,
                            float x0, float x1, float z0, float z1,
                            float y00, float y01, float y11, float y10,
                            float tile_scale, Color tint) {
    float u0 = x0 / tile_scale, u1 = x1 / tile_scale;
    float v0 = z0 / tile_scale, v1 = z1 / tile_scale;
    rlSetTexture(t.id);
    rlBegin(RL_QUADS);
      rlColor4ub(tint.r, tint.g, tint.b, tint.a);
      rlNormal3f(0, 1, 0);
      rlTexCoord2f(u0, v0); rlVertex3f(x0, y00, z0);
      rlTexCoord2f(u0, v1); rlVertex3f(x0, y01, z1);
      rlTexCoord2f(u1, v1); rlVertex3f(x1, y11, z1);
      rlTexCoord2f(u1, v0); rlVertex3f(x1, y10, z0);
    rlEnd();
    rlSetTexture(0);
}

/* Vertical riser quad — fills the gap between two different floor heights.
 * Drawn double-sided so it's visible from the lower floor looking up. */
static void draw_riser(Texture2D t,
                        float ax, float az, float bx, float bz,
                        float y_lo, float y_hi, float tile_scale, Color tint) {
    float len = sqrtf((bx-ax)*(bx-ax) + (bz-az)*(bz-az));
    float uh = y_hi / tile_scale, ul = y_lo / tile_scale;
    float v0 = 0.0f,  v1 = len / tile_scale;
    rlSetTexture(t.id);
    rlDisableBackfaceCulling();
    rlBegin(RL_QUADS);
      rlColor4ub(tint.r, tint.g, tint.b, tint.a);
      rlTexCoord2f(v0, ul); rlVertex3f(ax, y_lo, az);
      rlTexCoord2f(v0, uh); rlVertex3f(ax, y_hi, az);
      rlTexCoord2f(v1, uh); rlVertex3f(bx, y_hi, bz);
      rlTexCoord2f(v1, ul); rlVertex3f(bx, y_lo, bz);
    rlEnd();
    rlEnableBackfaceCulling();
    rlSetTexture(0);
}

/* Per-map color palette — wall tint is set by render_world before draw_map. */
static Color g_map_wall_tint  = {255, 255, 255, 255};
static Color g_map_floor_tint = {255, 255, 255, 255};
static Color g_map_ceil_tint  = {140, 145, 160, 255};  /* always dimmer + blue-shifted */

static void draw_map(const Map* m) {
    if (!m) return;
    float cs = m->cell_size;
    float tile_scale = cs;

    for (int z = 0; z < m->h; z++) {
        for (int x = 0; x < m->w; x++) {
            const Cell* c = &m->cells[z * m->w + x];
            float x0 = x * cs, x1 = x0 + cs;
            float z0 = z * cs, z1 = z0 + cs;
            Vector3 mid = { x0 + cs * 0.5f, 0, z0 + cs * 0.5f };

            if (c->flags & 0x1) {
                /* Solid wall — 6m tall to match raised default ceiling height */
                draw_textured_cube(tex_wall, (Vector3){mid.x, 3.0f, mid.z}, cs, 6.0f, cs, g_map_wall_tint);
                continue;
            }

            bool is_ramp = (c->flags & 0x02) != 0;
            int  rdir    = (c->flags >> 2) & 0x3;

            if (is_ramp) {
                float fh = c->floor_h;
                float y00, y01, y10, y11;
                switch (rdir) {
                    case 0: y00=fh+0; y01=fh+0; y10=fh+1; y11=fh+1; break;
                    case 1: y00=fh+1; y01=fh+1; y10=fh+0; y11=fh+0; break;
                    case 2: y00=fh+0; y01=fh+1; y10=fh+0; y11=fh+1; break;
                    default:y00=fh+1; y01=fh+0; y10=fh+1; y11=fh+0; break;
                }
                draw_ramp_quad(tex_floor, x0, x1, z0, z1, y00, y01, y11, y10, tile_scale, g_map_floor_tint);
                draw_floor_quad(tex_ceiling, x0, x1, c->ceil_h, z0, z1, tile_scale, g_map_ceil_tint);
            } else {
                draw_floor_quad(tex_floor,   x0, x1, c->floor_h, z0, z1, tile_scale, g_map_floor_tint);
                draw_floor_quad(tex_ceiling, x0, x1, c->ceil_h,  z0, z1, tile_scale, g_map_ceil_tint);
            }

            /* Riser walls: only for flat cells. Ramp cells are transitional by
             * nature — their side gaps are triangular and don't suit flat risers. */
            if (!is_ramp) {
                float my_floor = c->floor_h;
                const int rdx[4] = {  1, -1,  0,  0 };
                const int rdz[4] = {  0,  0,  1, -1 };
                const float rex0[4] = { x1, x0, x0, x0 };
                const float rex1[4] = { x1, x0, x1, x1 };
                const float rez0[4] = { z0, z0, z1, z0 };
                const float rez1[4] = { z1, z1, z1, z0 };

                for (int d = 0; d < 4; d++) {
                    const Cell* nb = map_cell_at(m, x + rdx[d], z + rdz[d]);
                    if (!nb || (nb->flags & 0x1)) continue;
                    float nb_floor = nb->floor_h;
                    /* For ramp neighbor: determine height at the shared face.
                     * Only the face that is the HIGH end of the ramp adds 1m. */
                    if (nb->flags & 0x02) {
                        int nd = (nb->flags >> 2) & 0x3;
                        if      (d==0 && nd==1) nb_floor += 1.0f; /* w-ramp high west face */
                        else if (d==1 && nd==0) nb_floor += 1.0f; /* e-ramp high east face */
                        else if (d==2 && nd==3) nb_floor += 1.0f; /* n-ramp high north face */
                        else if (d==3 && nd==2) nb_floor += 1.0f; /* s-ramp high south face */
                        /* perpendicular ramp side: use floor_h (no riser) */
                    }
                    if (my_floor <= nb_floor) continue;
                    draw_riser(tex_wall,
                               rex0[d], rez0[d], rex1[d], rez1[d],
                               nb_floor, my_floor, tile_scale, g_map_wall_tint);
                }
            }
        }
    }
}

/* Lazy-load a custom player model for the given slot. Returns NULL if no model
 * is configured or the file doesn't exist. Invalidates cache when path changes. */
static Model* get_player_model(int slot) {
    if (slot < 0 || slot >= OAS_MAX_PLAYERS) return NULL;
    const char* path = script_get_player_model(slot);
    if (!path || !path[0]) {
        /* No model requested — free any cached model */
        if (g_player_model_loaded[slot]) {
            UnloadModel(g_player_model[slot]);
            g_player_model_loaded[slot] = false;
            g_player_model_path[slot][0] = '\0';
        }
        return NULL;
    }
    /* Invalidate if path changed */
    if (g_player_model_loaded[slot] &&
        strncmp(g_player_model_path[slot], path, 255) != 0) {
        UnloadModel(g_player_model[slot]);
        g_player_model_loaded[slot] = false;
    }
    if (!g_player_model_loaded[slot]) {
        snprintf(g_player_model_path[slot], 256, "%s", path);
        if (FileExists(path)) {
            Model m = LoadModel(path);
            if (m.meshCount > 0) {
                g_player_model[slot] = m;
                g_player_model_loaded[slot] = true;
                LOG_I("[render] loaded custom player model slot %d: %s", slot, path);
            } else {
                UnloadModel(m);
                LOG_W("[render] custom player model failed to load: %s", path);
                /* Store empty path so we don't retry every frame */
                g_player_model_path[slot][0] = '\0';
            }
        }
    }
    return g_player_model_loaded[slot] ? &g_player_model[slot] : NULL;
}

/* Simple humanoid model: blocky Doom-style body built from cubes. */
static void draw_player_model(const OasEntity* e) {
    int slot = (int)e->owner;

    /* ---- Custom 3D model (set by script via oas.set_player_model) ---- */
    Model* cm = get_player_model(slot);
    if (cm) {
        /* Most humanoid GLBs/OBJs are authored facing +Z.
         * OAS yaw=0 is facing -Z, so we add 180° to align correctly. */
        float yaw_deg = e->yaw * (180.0f / 3.14159265f) + 180.0f;
        /* Scale 1.0 = 1 world unit. Models should be ~1.8u tall.
         * Positioned at foot level (e->pos.y = floor). */
        DrawModelEx(*cm, e->pos, (Vector3){0, 1, 0}, yaw_deg,
                    (Vector3){1.0f, 1.0f, 1.0f}, WHITE);

        /* Spawn protection shimmer still drawn for custom models */
        if (e->spawn_protect > 0.0f) {
            float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 10.0f);
            unsigned char a = (unsigned char)(120 + pulse * 100);
            DrawCube((Vector3){e->pos.x, e->pos.y + 1.0f, e->pos.z},
                     1.4f, 2.2f, 1.4f, (Color){255, 220, 120, (unsigned char)(a / 4)});
        }
        /* Team ring at feet */
        if (e->team == 1 || e->team == 2) {
            Color ring = (e->team == 1)
                ? (Color){255, 80, 70, 180}
                : (Color){80, 150, 255, 180};
            DrawCube((Vector3){e->pos.x, e->pos.y + 0.02f, e->pos.z},
                     1.2f, 0.04f, 1.2f, ring);
        }
        return;
    }

    /* ---- Procedural humanoid (default fallback) ---- */
    /* Team 1 = RED (CTF red base), Team 2 = BLUE, Team 0 = neutral */
    Color body, body_dark, shoulder;
    if (e->team == 1) {          /* Red team */
        body      = (Color){220, 70, 60, 255};
        body_dark = (Color){150, 40, 35, 255};
        shoulder  = (Color){180, 55, 48, 255};
    } else if (e->team == 2) {   /* Blue team */
        body      = (Color){80, 140, 230, 255};
        body_dark = (Color){45, 85, 160, 255};
        shoulder  = (Color){60, 110, 190, 255};
    } else {
        /* 16 distinct dark sci-fi armor colors — each slot gets a fixed identity
         * so players are immediately recognisable by color in FFA. */
        static const Color ARMOR[16] = {
            {175, 175, 190, 255},  /*  0 — ghost grey   */
            {150,  55,  50, 255},  /*  1 — dark crimson */
            { 55, 130, 155, 255},  /*  2 — teal         */
            {155, 130,  45, 255},  /*  3 — gold         */
            { 75, 100, 160, 255},  /*  4 — cobalt       */
            {130,  70, 150, 255},  /*  5 — violet       */
            { 60, 145,  80, 255},  /*  6 — jungle green */
            {170,  90,  45, 255},  /*  7 — ember orange */
            {105, 110, 140, 255},  /*  8 — slate        */
            {150,  55,  90, 255},  /*  9 — magenta      */
            { 45, 140, 138, 255},  /* 10 — cyan         */
            {138, 138,  48, 255},  /* 11 — olive        */
            { 88,  60, 148, 255},  /* 12 — indigo       */
            {148, 118,  68, 255},  /* 13 — bronze       */
            { 65, 115,  68, 255},  /* 14 — army green   */
            {115,  48,  48, 255},  /* 15 — rust red     */
        };
        body      = ARMOR[e->owner % 16];
        body_dark = (Color){body.r * 3/5, body.g * 3/5, body.b * 3/5, 255};
        shoulder  = (Color){body.r * 4/5, body.g * 4/5, body.b * 4/5, 255};
    }
    /* Visor glow: cyan for FFA, team-colored for team modes */
    Color visor;
    if      (e->team == 1) visor = (Color){255, 80,  80,  220};
    else if (e->team == 2) visor = (Color){ 80, 160, 255, 220};
    else                   visor = (Color){ 80, 220, 200, 220};

    Color helmet     = (Color){ body.r*3/5, body.g*3/5, body.b*3/5, 255 };
    Color pants      = (Color){  40,  42,  55, 255 };
    Color boots      = (Color){  25,  22,  18, 255 };
    Color kneepads   = (Color){  55,  55,  68, 255 };
    float yaw = e->yaw;
    Vector3 base = e->pos;

    /* Team ring at feet — a flat colored disc, highly visible in team modes */
    if (e->team == 1 || e->team == 2) {
        Color ring = (e->team == 1)
            ? (Color){255, 80, 70, 180}
            : (Color){80, 150, 255, 180};
        /* Draw a flat ring: cube at y=0.02, very thin, slightly wider than player */
        DrawCube((Vector3){base.x, base.y + 0.02f, base.z}, 1.2f, 0.04f, 1.2f, ring);
        /* Inner hollow */
        DrawCube((Vector3){base.x, base.y + 0.03f, base.z}, 0.8f, 0.05f, 0.8f,
                 (Color){0, 0, 0, 0});
    }

    /* Spawn protection shimmer — pulsing gold glow around the player */
    if (e->spawn_protect > 0.0f) {
        float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 10.0f);
        unsigned char a = (unsigned char)(120 + pulse * 100);
        /* Expanding cube aura */
        DrawCube((Vector3){base.x, base.y + 1.0f, base.z}, 1.4f, 2.2f, 1.4f,
                 (Color){255, 220, 120, (unsigned char)(a / 4)});
        DrawCube((Vector3){base.x, base.y + 1.0f, base.z}, 1.1f, 2.1f, 1.1f,
                 (Color){255, 240, 160, (unsigned char)(a / 6)});
    }

    /* Movement speed (horizontal) drives walk cycle */
    float hspeed = sqrtf(e->vel.x * e->vel.x + e->vel.z * e->vel.z);
    bool moving = hspeed > 0.5f;
    float t = (float)GetTime();
    float cycle_speed = moving ? 8.0f : 0.0f;
    float phase = t * cycle_speed;
    float leg_swing = moving ? sinf(phase) * 0.25f : 0.0f;
    float arm_swing = moving ? sinf(phase) * 0.15f : 0.0f;
    float head_bob  = moving ? fabsf(sinf(phase * 2.0f)) * 0.04f : 0.0f;

    float fx = -sinf(yaw), fz = -cosf(yaw);
    Vector3 fwd = {fx, 0, fz};

    /* Legs (two cubes) — swing opposite phases when walking */
    Vector3 leg_off = { 0.14f * cosf(yaw), 0, -0.14f * sinf(yaw) };
    Vector3 leg_fwd_l = Vector3Scale(fwd,  leg_swing);
    Vector3 leg_fwd_r = Vector3Scale(fwd, -leg_swing);
    Vector3 lL = {base.x + leg_off.x + leg_fwd_l.x, 0, base.z + leg_off.z + leg_fwd_l.z};
    Vector3 lR = {base.x - leg_off.x + leg_fwd_r.x, 0, base.z - leg_off.z + leg_fwd_r.z};
    /* Upper leg */
    DrawCube((Vector3){lL.x, base.y + 0.55f, lL.z}, 0.24f, 0.55f, 0.24f, pants);
    DrawCube((Vector3){lR.x, base.y + 0.55f, lR.z}, 0.24f, 0.55f, 0.24f, pants);
    /* Kneepads */
    DrawCube((Vector3){lL.x, base.y + 0.45f, lL.z + fz * 0.06f}, 0.22f, 0.10f, 0.08f, kneepads);
    DrawCube((Vector3){lR.x, base.y + 0.45f, lR.z + fz * 0.06f}, 0.22f, 0.10f, 0.08f, kneepads);
    /* Boots */
    DrawCube((Vector3){lL.x, base.y + 0.15f, lL.z}, 0.26f, 0.28f, 0.30f, boots);
    DrawCube((Vector3){lR.x, base.y + 0.15f, lR.z}, 0.26f, 0.28f, 0.30f, boots);

    /* Torso — two-tone (darker belt/waist, lighter chest) */
    DrawCube((Vector3){base.x, base.y + 1.05f, base.z}, 0.58f, 0.6f, 0.38f, body);
    DrawCube((Vector3){base.x, base.y + 0.82f, base.z}, 0.62f, 0.10f, 0.42f, body_dark); /* belt */

    /* Shoulder pads (slightly darker than body) */
    Vector3 shoulder_off = { 0.28f * cosf(yaw), 0, -0.28f * sinf(yaw) };
    DrawCube((Vector3){base.x + shoulder_off.x, base.y + 1.28f, base.z + shoulder_off.z}, 0.20f, 0.15f, 0.22f, shoulder);
    DrawCube((Vector3){base.x - shoulder_off.x, base.y + 1.28f, base.z - shoulder_off.z}, 0.20f, 0.15f, 0.22f, shoulder);

    /* Head + helmet */
    float hy = base.y + 1.58f + head_bob;
    /* Base head */
    DrawCube((Vector3){base.x, hy, base.z}, 0.30f, 0.30f, 0.30f, body_dark);
    /* Helmet shell — slightly larger, team/body colored */
    DrawCube((Vector3){base.x, hy + 0.04f, base.z}, 0.34f, 0.26f, 0.34f, helmet);
    /* Helmet top ridge */
    DrawCube((Vector3){base.x, hy + 0.18f, base.z - fz * 0.02f}, 0.14f, 0.06f, 0.28f, helmet);
    /* Visor — glowing horizontal slit across the front */
    Vector3 visor_c = {base.x + fx * 0.16f, hy + 0.02f, base.z + fz * 0.16f};
    DrawCube(visor_c, 0.22f, 0.06f, 0.02f, visor);
    /* Visor soft glow halo */
    DrawCube(visor_c, 0.26f, 0.10f, 0.04f, (Color){visor.r, visor.g, visor.b, 60});

    /* Arms — swing during walk (opposite of legs) */
    Vector3 arm_off = { 0.36f * cosf(yaw), 0, -0.36f * sinf(yaw) };
    Vector3 arm_fwd_l = Vector3Scale(fwd, -arm_swing);
    Vector3 arm_fwd_r = Vector3Scale(fwd,  arm_swing);
    DrawCube((Vector3){base.x + arm_off.x + arm_fwd_l.x, base.y + 1.05f, base.z + arm_off.z + arm_fwd_l.z}, 0.14f, 0.55f, 0.14f, body_dark);
    DrawCube((Vector3){base.x - arm_off.x + arm_fwd_r.x, base.y + 1.05f, base.z - arm_off.z + arm_fwd_r.z}, 0.14f, 0.55f, 0.14f, body_dark);
    /* Gloves */
    DrawCube((Vector3){base.x + arm_off.x + arm_fwd_l.x, base.y + 0.75f, base.z + arm_off.z + arm_fwd_l.z}, 0.16f, 0.14f, 0.16f, pants);
    DrawCube((Vector3){base.x - arm_off.x + arm_fwd_r.x, base.y + 0.75f, base.z - arm_off.z + arm_fwd_r.z}, 0.16f, 0.14f, 0.16f, pants);

    /* Weapon held out in front */
    if (!(e->flags & EF_DEAD)) {
        /* Pick weapon color to match viewmodel */
        Color gun_main = (Color){40, 40, 45, 255};
        Color gun_high = (Color){100, 100, 110, 255};
        switch (e->weapon) {
            case 0: gun_main = (Color){90, 90, 100, 255}; gun_high = (Color){160, 160, 170, 255}; break;
            case 1: gun_main = (Color){85, 60, 40, 255};  gun_high = (Color){140, 100, 70, 255}; break;
            case 2: gun_main = (Color){80, 45, 40, 255};  gun_high = (Color){130, 75, 55, 255};  break;
            case 3: gun_main = (Color){45, 70, 100, 255}; gun_high = (Color){90, 130, 170, 255}; break;
        }
        Vector3 gunpos = { base.x + fx * 0.55f + arm_off.x * 0.7f,
                           base.y + 1.18f,
                           base.z + fz * 0.55f + arm_off.z * 0.7f };
        DrawCube(gunpos, 0.55f, 0.12f, 0.14f, gun_main);
        /* Top highlight */
        DrawCube((Vector3){gunpos.x, gunpos.y + 0.07f, gunpos.z}, 0.55f, 0.03f, 0.14f, gun_high);
        /* Muzzle */
        Vector3 muzzle = { gunpos.x + fx * 0.22f, gunpos.y, gunpos.z + fz * 0.22f };
        DrawCube(muzzle, 0.10f, 0.10f, 0.12f, (Color){20,20,25,255});

        if (e->fire_anim > 0) {
            Vector3 flash = { gunpos.x + fx * 0.35f, gunpos.y, gunpos.z + fz * 0.35f };
            Color flash_col = (Color){255, 220, 100, 220};
            float flash_r = 0.25f;
            if (e->weapon == 3) { flash_col = (Color){140, 220, 255, 220}; flash_r = 0.18f; }
            else if (e->weapon == 2) flash_r = 0.45f;
            else if (e->weapon == 1) flash_r = 0.35f;
            DrawSphere(flash, flash_r, flash_col);
        }
    } else {
        /* Death: flattened red form on the ground */
        DrawCube((Vector3){base.x, base.y + 0.18f, base.z}, 0.9f, 0.3f, 0.9f, (Color){80, 30, 30, 255});
        DrawCube((Vector3){base.x, base.y + 0.05f, base.z}, 0.95f, 0.05f, 0.95f, (Color){60, 20, 20, 255});
    }
}

static void draw_player_quad_aura(const Game* g, const OasEntity* e) {
    if (e->owner >= OAS_MAX_PLAYERS) return;
    if (g->quad_time[e->owner] <= 0.0f) return;
    float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 5.0f);
    unsigned char a = (unsigned char)(40.0f + 30.0f * pulse);
    DrawSphere(Vector3Add(e->pos, (Vector3){0, 0.9f, 0}), 0.75f, (Color){60, 140, 255, a});
}

static void draw_pickup(const OasEntity* e, double time) {
    if (e->flags & EF_PICKED_UP) return;
    float bob  = sinf((float)time * 2.5f) * 0.18f;
    float rot  = (float)time * 70.0f;
    float base_y = e->pos.y + 0.48f + bob;
    float px = e->pos.x, pz = e->pos.z;

    rlPushMatrix();
    rlTranslatef(px, base_y, pz);
    rlRotatef(rot, 0, 1, 0);

    switch (e->team) {
        case PICKUP_ARMOR: {
            /* Blue shield: wide hexagonal stack */
            Color c  = (Color){80, 180, 255, 255};
            Color cd = (Color){40, 110, 200, 255};
            Color cg = (Color){120, 210, 255, 100};
            DrawCube((Vector3){0,0,0},      0.44f, 0.10f, 0.44f, cd);
            DrawCube((Vector3){0,0.12f,0},  0.40f, 0.10f, 0.40f, c);
            DrawCube((Vector3){0,0.24f,0},  0.34f, 0.10f, 0.34f, c);
            DrawCube((Vector3){0,0.34f,0},  0.24f, 0.10f, 0.24f, cd);
            /* Outer glow — larger for dark environment visibility */
            DrawCube((Vector3){0,0.12f,0},  0.60f, 0.44f, 0.60f, cg);
            break;
        }
        case PICKUP_HEALTH: {
            /* Red cross / plus */
            Color c  = (Color){230, 60, 80, 255};
            Color cg = (Color){255, 80, 100, 90};
            DrawCube((Vector3){0,0,0},      0.38f, 0.14f, 0.14f, c); /* horizontal */
            DrawCube((Vector3){0,0,0},      0.14f, 0.14f, 0.38f, c); /* vertical arm */
            DrawCube((Vector3){0,0.08f,0},  0.38f, 0.12f, 0.12f, c);
            DrawCube((Vector3){0,0.08f,0},  0.12f, 0.12f, 0.38f, c);
            DrawCube((Vector3){0,0,0},      0.58f, 0.36f, 0.58f, cg);
            break;
        }
        case PICKUP_ROCKETS: {
            /* Orange rocket: cylinder body + nose + fins */
            Color body = (Color){220, 100, 30, 255};
            Color nose = (Color){255, 60, 40, 255};
            Color fin  = (Color){180, 70, 20, 255};
            Color cg   = (Color){255, 140, 40, 80};
            DrawCylinderEx((Vector3){0,-0.18f,0}, (Vector3){0,0.18f,0}, 0.10f, 0.10f, 8, body);
            DrawCylinderEx((Vector3){0, 0.18f,0}, (Vector3){0,0.32f,0}, 0.10f, 0.01f, 8, nose);
            /* Fins */
            DrawCube((Vector3){ 0.10f,-0.12f,0}, 0.08f,0.12f,0.04f, fin);
            DrawCube((Vector3){-0.10f,-0.12f,0}, 0.08f,0.12f,0.04f, fin);
            DrawCube((Vector3){0,-0.12f, 0.10f}, 0.04f,0.12f,0.08f, fin);
            DrawCube((Vector3){0,-0.12f,-0.10f}, 0.04f,0.12f,0.08f, fin);
            DrawCylinderEx((Vector3){0,-0.22f,0}, (Vector3){0,0.36f,0}, 0.26f, 0.26f, 8, cg);
            break;
        }
        case PICKUP_RAILS: {
            /* Purple crystal shard: tall faceted prism */
            Color c  = (Color){180, 80, 255, 255};
            Color ct = (Color){220, 140, 255, 255};
            Color cg = (Color){200, 100, 255, 100};
            DrawCylinderEx((Vector3){0,-0.24f,0}, (Vector3){0, 0.10f,0}, 0.10f, 0.13f, 6, c);
            DrawCylinderEx((Vector3){0, 0.10f,0}, (Vector3){0, 0.30f,0}, 0.13f, 0.01f, 6, ct);
            /* Inner bright core */
            DrawCylinderEx((Vector3){0,-0.18f,0}, (Vector3){0, 0.08f,0}, 0.04f, 0.04f, 6,
                           (Color){230,180,255,200});
            DrawCylinderEx((Vector3){0,-0.28f,0}, (Vector3){0, 0.34f,0}, 0.28f, 0.28f, 6, cg);
            break;
        }
        case PICKUP_SHELLS: {
            /* Yellow shell box: compact rounded cartridge */
            Color c  = (Color){220, 190, 40, 255};
            Color cd = (Color){160, 130, 20, 255};
            Color cg = (Color){255, 230, 80, 80};
            DrawCylinderEx((Vector3){0,-0.14f,0}, (Vector3){0,0.14f,0}, 0.14f, 0.14f, 8, c);
            DrawCylinderEx((Vector3){0, 0.14f,0}, (Vector3){0,0.20f,0}, 0.14f, 0.09f, 8, cd);
            DrawCube((Vector3){0,-0.14f,0}, 0.30f, 0.04f, 0.30f, cd);
            DrawCylinderEx((Vector3){0,-0.18f,0}, (Vector3){0,0.24f,0}, 0.30f, 0.30f, 8, cg);
            break;
        }
        case PICKUP_QUAD: {
            /* Quad Damage: spinning blue energy cube with electric corner spikes */
            Color cc  = (Color){40,  140, 255, 255};   /* electric blue */
            Color cch = (Color){140, 220, 255, 255};   /* bright highlight */
            Color cg  = (Color){80,  160, 255, 70};    /* glow */
            Color cgi = (Color){120, 200, 255, 150};   /* bright inner glow */
            /* Outer glow halo — enlarged for dark environment */
            DrawSphere((Vector3){0, 0.1f, 0}, 0.52f, (Color){60, 140, 255, 60});
            /* Main cube */
            DrawCube((Vector3){0, 0.0f, 0}, 0.36f, 0.36f, 0.36f, cc);
            DrawCubeWires((Vector3){0, 0.0f, 0}, 0.38f, 0.38f, 0.38f, cch);
            /* Inner bright core */
            DrawCube((Vector3){0, 0.0f, 0}, 0.16f, 0.16f, 0.16f, cgi);
            /* Corner spike lines extending from the cube corners */
            float s = 0.20f;
            DrawCylinder((Vector3){-s,-s,-s}, 0.03f, 0.0f, 0.14f, 4, cch);
            DrawCylinder((Vector3){ s,-s,-s}, 0.03f, 0.0f, 0.14f, 4, cch);
            DrawCylinder((Vector3){-s, s,-s}, 0.03f, 0.0f, 0.14f, 4, cch);
            DrawCylinder((Vector3){ s, s,-s}, 0.03f, 0.0f, 0.14f, 4, cch);
            /* Surrounding flat glow disc */
            DrawCylinderEx((Vector3){0,-0.20f,0}, (Vector3){0,0.22f,0}, 0.36f, 0.36f, 8, cg);
            break;
        }
        case PICKUP_MEGAHEALTH: {
            /* Mega Health: tall emerald green orb with cross emblem */
            Color gc  = (Color){40,  220, 100, 255};   /* bright green */
            Color gch = (Color){160, 255, 200, 255};   /* highlight */
            Color gd  = (Color){20,  140, 60,  255};   /* dark */
            Color gg  = (Color){60,  200, 100, 50};    /* glow */
            /* Outer glow — enlarged for dark environment */
            DrawSphere((Vector3){0, 0.15f, 0}, 0.60f, (Color){50, 220, 100, 55});
            /* Main orb */
            DrawSphere((Vector3){0, 0.15f, 0}, 0.35f, gc);
            /* Bright top highlight */
            DrawSphere((Vector3){0, 0.32f, 0}, 0.15f, gch);
            /* Cross emblem on front face */
            DrawCube((Vector3){0, 0.15f,-0.37f}, 0.08f, 0.24f, 0.02f, gch);  /* vertical */
            DrawCube((Vector3){0, 0.15f,-0.37f}, 0.24f, 0.08f, 0.02f, gch);  /* horizontal */
            /* Equatorial glow ring */
            DrawCylinderEx((Vector3){0,-0.08f,0}, (Vector3){0,0.40f,0}, 0.40f, 0.40f, 10, gg);
            (void)gd;
            break;
        }
        case PICKUP_MG_AMMO: {
            /* Green ammo belt box: flat box + belt strip + bolt detail */
            Color cb  = (Color){60,  100, 55,  255};   /* dark olive box */
            Color cbh = (Color){90,  145, 80,  255};   /* highlight */
            Color belt= (Color){200, 180, 60,  255};   /* ammo belt gold */
            Color cg  = (Color){80,  200, 60,  80};    /* glow */
            /* Box body */
            DrawCube((Vector3){0, 0.0f, 0}, 0.40f, 0.22f, 0.26f, cb);
            DrawCube((Vector3){0, 0.11f, 0}, 0.40f, 0.02f, 0.26f, cbh);
            /* Belt strip across the front */
            DrawCube((Vector3){0, 0.04f, -0.14f}, 0.38f, 0.08f, 0.01f, belt);
            /* Rows of rounds visible in strip */
            for (int i = -2; i <= 2; i++) {
                DrawCylinder((Vector3){(float)i * 0.07f, 0.04f, -0.145f}, 0.02f, 0.02f, 0.06f, 5,
                             (Color){220, 210, 100, 255});
            }
            /* Glow halo */
            DrawCylinderEx((Vector3){0,-0.18f,0}, (Vector3){0,0.26f,0}, 0.36f, 0.36f, 8, cg);
            break;
        }
        default: {
            DrawCube((Vector3){0,0,0}, 0.4f, 0.4f, 0.4f, GRAY);
            break;
        }
    }

    rlPopMatrix();
}

static void draw_entities(const Game* g, int skip_slot) {
    double time = GetTime();
    for (int i = 0; i < g->ent_count; i++) {
        const OasEntity* e = &g->ents[i];
        if (!e->active) continue;
        switch (e->type) {
            case ENT_PLAYER: {
                if (e->owner == (uint8_t)skip_slot) continue;
                draw_player_model(e);
                draw_player_quad_aura(g, e);
                break;
            }
            case ENT_PROJECTILE: {
                /* Rocket — nose + bright exhaust glow */
                DrawSphere(e->pos, 0.17f, (Color){220, 90,  40, 255});
                DrawSphere(e->pos, 0.28f, (Color){255, 200, 80, 90});
                /* Flame trail: 3 fading spheres offset backward along velocity */
                float spd = sqrtf(e->vel.x*e->vel.x + e->vel.y*e->vel.y + e->vel.z*e->vel.z);
                if (spd > 0.01f) {
                    float inv = 1.0f / spd;
                    float dx = -e->vel.x * inv, dy = -e->vel.y * inv, dz = -e->vel.z * inv;
                    for (int ti = 1; ti <= 3; ti++) {
                        float off = ti * 0.22f;
                        Vector3 tp = { e->pos.x + dx*off, e->pos.y + dy*off, e->pos.z + dz*off };
                        unsigned char ta = (unsigned char)(180 - ti * 50);
                        float tr = 0.28f - ti * 0.06f;
                        DrawSphere(tp, tr, (Color){255, 140 - ti*30, 20, ta});
                    }
                }
                break;
            }
            case ENT_PICKUP:
                draw_pickup(e, time);
                break;
            case ENT_EFFECT: {
                if (e->team == 2) {
                    /* Explosion — layered fireball: bright core, outer fireball,
                     * dark smoke shell, ground ring */
                    float total = 0.45f;
                    float age  = total - e->lifetime;
                    float t    = e->lifetime / total;      /* 1→0 */
                    float r0   = 0.25f + age * 6.0f;      /* inner core — fast */
                    float r1   = 0.40f + age * 9.5f;      /* mid fireball */
                    float r2   = 0.55f + age * 12.0f;     /* outer smoke shell */
                    unsigned char ac = (unsigned char)(t * t * 255.0f);       /* core alpha */
                    unsigned char af = (unsigned char)(t * 190.0f);            /* fireball */
                    unsigned char as_ = (unsigned char)(t * (1.0f - t) * 4.0f * 100.0f); /* smoke peaks mid */
                    /* Outer smoke */
                    DrawSphere(e->pos, r2, (Color){50, 40, 35, as_});
                    /* Mid fireball */
                    DrawSphere(e->pos, r1, (Color){255, 130, 30, af});
                    /* Bright core */
                    DrawSphere(e->pos, r0, (Color){255, 240, 180, ac});
                    /* Ground scorch ring — only while close to peak */
                    if (t > 0.3f) {
                        float ring_r = r1 * 0.8f;
                        unsigned char ra = (unsigned char)(af * 0.6f);
                        Vector3 gp = { e->pos.x, e->pos.y - r0 * 0.5f, e->pos.z };
                        DrawCircle3D(gp, ring_r, (Vector3){1,0,0}, 90.0f,
                                     (Color){255, 100, 20, ra});
                    }
                } else if (e->team == 1) {
                    /* Tracer: pos = start, vel = endpoint (abused field) */
                    if (e->weapon == 3) {
                        /* Beam starts at muzzle offset so it's visible first-person */
                        float t = e->lifetime / 0.5f;
                        unsigned char a_core = (unsigned char)(255.0f * t);
                        unsigned char a_glow = (unsigned char)(120.0f * t);
                        DrawCylinderEx(e->pos, e->vel, 0.03f, 0.03f, 6,
                                       (Color){210, 235, 255, a_core});
                        DrawCylinderEx(e->pos, e->vel, 0.10f, 0.10f, 6,
                                       (Color){40, 120, 255, a_glow});
                    } else if (e->weapon == 2) {
                        DrawLine3D(e->pos, e->vel, (Color){255, 200, 100, 255});
                    } else {
                        DrawLine3D(e->pos, e->vel, WHITE);
                    }
                } else if (e->team == 4) {
                    /* Hitscan impact puff */
                    float age = 0.12f - e->lifetime;
                    float radius = 0.05f + age * 2.5f;
                    unsigned char a = (unsigned char)(e->lifetime / 0.12f * 200.0f);
                    Color col = e->weapon
                        ? (Color){220, 50, 50, a}      /* flesh: red */
                        : (Color){210, 190, 150, a};   /* wall: concrete dust */
                    DrawSphere(e->pos, radius, col);
                } else if (e->team == 3) {
                    /* Gib — tumbling blood/body chunk. pitch field holds a
                     * color variance (80-120 brightness factor). Rotates by
                     * variant (weapon field) to give visual variety. */
                    unsigned char brightness = (unsigned char)e->pitch;
                    unsigned char alpha = (unsigned char)oas_clampf(e->lifetime * 200.0f, 0.0f, 255.0f);
                    Color gib_col;
                    switch (e->weapon) {
                        case 0: gib_col = (Color){180, 30, 30, alpha}; break;      /* blood red */
                        case 1: gib_col = (Color){140, 25, 25, alpha}; break;      /* dark red */
                        case 2: gib_col = (Color){200, 180, 140, alpha}; break;    /* bone */
                        default: gib_col = (Color){brightness, 40, 40, alpha}; break;
                    }
                    float tumble = (float)time * 8.0f + e->id;
                    float size = 0.12f + (e->weapon == 2 ? 0.04f : 0.0f);
                    rlPushMatrix();
                    rlTranslatef(e->pos.x, e->pos.y, e->pos.z);
                    rlRotatef(tumble * 30.0f, 1.0f, 0.5f, 0.2f);
                    DrawCube((Vector3){0, 0, 0}, size, size, size, gib_col);
                    DrawCubeWires((Vector3){0, 0, 0}, size, size, size,
                                  (Color){0, 0, 0, alpha});
                    rlPopMatrix();
                } else if (e->team == 5) {
                    /* Spawn flash: expanding horizontal ring + brief vertical beam */
                    float total = 0.55f;
                    float age = total - e->lifetime;       /* 0→total as effect plays */
                    float t   = e->lifetime / total;       /* 1→0 */
                    float ring_r = age * 2.8f + 0.15f;
                    unsigned char ring_a = (unsigned char)(210.0f * t * t);
                    DrawCircle3D(e->pos, ring_r, (Vector3){1,0,0}, 90.0f,
                                 (Color){255, 255, 140, ring_a});
                    DrawCircle3D(e->pos, ring_r * 0.7f, (Vector3){1,0,0}, 90.0f,
                                 (Color){255, 240, 80, (unsigned char)(ring_a / 2)});
                    /* Beam only in first half — fades as ring expands */
                    if (t > 0.45f) {
                        float bt = (t - 0.45f) / 0.55f;
                        unsigned char ba = (unsigned char)(200.0f * bt);
                        Vector3 top = { e->pos.x, e->pos.y + 4.5f, e->pos.z };
                        DrawCylinderEx(e->pos, top, 0.18f, 0.02f, 6,
                                       (Color){255, 255, 200, ba});
                    }
                } else if (e->team == 6) {
                    /* Double jump burst: quick outward ring at feet */
                    float t = e->lifetime / 0.18f;   /* 1→0 */
                    float ring_r = (1.0f - t) * 1.4f + 0.1f;
                    unsigned char a = (unsigned char)(170.0f * t);
                    DrawCircle3D(e->pos, ring_r, (Vector3){1,0,0}, 90.0f,
                                 (Color){160, 210, 255, a});
                }
                break;
            }
            case ENT_FLAG: {
                /* CTF flag — pole + triangular flag fabric */
                Color col = (e->team == 1)
                    ? (Color){230, 50, 50, 255}    /* red */
                    : (Color){60, 120, 240, 255};  /* blue */
                Color pole_col = (Color){80, 60, 40, 255};
                float bob = sinf((float)time * 2.0f) * 0.08f;
                Vector3 base = e->pos;
                base.y += bob;
                /* Pole */
                DrawCube((Vector3){base.x, base.y + 1.0f, base.z}, 0.12f, 2.0f, 0.12f, pole_col);
                DrawCube((Vector3){base.x, base.y + 2.05f, base.z}, 0.2f, 0.15f, 0.2f, (Color){200, 180, 100, 255});
                /* Flag fabric: two overlapping cubes to fake a triangle */
                DrawCube((Vector3){base.x + 0.35f, base.y + 1.75f, base.z}, 0.6f, 0.3f, 0.04f, col);
                DrawCube((Vector3){base.x + 0.25f, base.y + 1.50f, base.z}, 0.4f, 0.2f, 0.04f, col);
                /* Wave effect: if carried, spin; if dropped, blink */
                if (e->flags & EF_FLAG_DROPPED) {
                    /* Brighten periodically so you can find it */
                    if (((int)(time * 3.0f)) & 1) {
                        DrawCube((Vector3){base.x + 0.35f, base.y + 1.75f, base.z},
                                 0.7f, 0.4f, 0.08f,
                                 (Color){col.r, col.g, col.b, 120});
                    }
                }
                break;
            }
            default: break;
        }
    }
}

/* Set by render_world each frame; read by render_hud to decide whether
 * to draw the 2D viewmodel silhouette, and for GetWorldToScreen projection. */
static bool     g_drew_3d_viewmodel = false;
static Camera3D g_last_cam;
static bool     g_last_cam_valid = false;

/* Death free-look: last alive eye position.  Stored each frame when the local
 * player is alive so the camera stays at the death spot (not the floor where
 * the body lands) while the player rotates their view during the death pause. */
static Vector3  g_death_cam_pos = {0};

/* Forward declaration — defined later after texture loaders */
static bool draw_viewmodel_3d(const Game* g, const OasEntity* me, Camera3D cam);

void render_world(const Game* g, float alpha) {
    (void)alpha;
    if (!tex_ready) return;
    const OasEntity* me = (g->local_player_slot >= 0)
        ? game_player_entity((Game*)g, g->local_player_slot)
        : NULL;
    Camera3D cam;
    if (me && !(me->flags & EF_DEAD)) {
        cam = build_camera(me, g->cam_shake);
        /* Store alive eye position for death free-look */
        g_death_cam_pos = cam.position;
    } else if (me && (me->flags & EF_DEAD)) {
        /* Death free-look: camera stays at death position, rotates with mouse */
        float cy = cosf(me->yaw), sy = sinf(me->yaw);
        float cp = cosf(me->pitch), sp = sinf(me->pitch);
        Vector3 fwd = { -sy * cp, sp, -cy * cp };
        cam.position  = g_death_cam_pos;
        cam.target    = Vector3Add(g_death_cam_pos, fwd);
        cam.up        = (Vector3){0, 1, 0};
        cam.fovy      = g_settings.fov;
        cam.projection = CAMERA_PERSPECTIVE;
    } else {
        cam = (Camera3D){
            .position = (Vector3){20, 12, 20},
            .target = (Vector3){10, 0, 10},
            .up = {0, 1, 0},
            .fovy = 90.0f, .projection = CAMERA_PERSPECTIVE
        };
    }
    g_last_cam = cam;
    g_last_cam_valid = true;
    BeginMode3D(cam);

    /* No skybox — ceiling tiles on open cells and tall solid walls close off the
     * top of every room, so there is no void to conceal. ClearBackground handles
     * the background color. */

    /* Per-map palette: set tints before draw_map so walls/floors pick them up. */
    if (g->map_name[0]) {
        if (strcmp(g->map_name, "dm_bunker") == 0) {
            /* Underground military: dark olive steel */
            g_map_wall_tint  = (Color){ 95, 108,  88, 255};
            g_map_floor_tint = (Color){ 75,  85,  70, 255};
            g_map_ceil_tint  = (Color){ 55,  68,  52, 255};
        } else if (strcmp(g->map_name, "dm_highrise") == 0) {
            /* Urban dystopia: cold blue-steel */
            g_map_wall_tint  = (Color){ 80,  95, 130, 255};
            g_map_floor_tint = (Color){ 60,  72, 100, 255};
            g_map_ceil_tint  = (Color){ 45,  55,  80, 255};
        } else if (strcmp(g->map_name, "dm_tower") == 0) {
            /* Alien facility: purple-grey */
            g_map_wall_tint  = (Color){ 95,  82, 128, 255};
            g_map_floor_tint = (Color){ 72,  62,  98, 255};
            g_map_ceil_tint  = (Color){ 52,  44,  74, 255};
        } else if (strcmp(g->map_name, "dm_arena") == 0) {
            /* Doom-style: dark red-brown hellstone */
            g_map_wall_tint  = (Color){118,  72,  62, 255};
            g_map_floor_tint = (Color){ 90,  52,  44, 255};
            g_map_ceil_tint  = (Color){ 64,  36,  30, 255};
        } else if (strcmp(g->map_name, "dm_vertigo") == 0) {
            /* Industrial underground: dark teal */
            g_map_wall_tint  = (Color){ 65,  98, 105, 255};
            g_map_floor_tint = (Color){ 48,  74,  80, 255};
            g_map_ceil_tint  = (Color){ 34,  54,  60, 255};
        } else {
            /* Default: dark neutral sci-fi grey */
            g_map_wall_tint  = (Color){ 88,  90, 108, 255};
            g_map_floor_tint = (Color){ 65,  67,  82, 255};
            g_map_ceil_tint  = (Color){ 48,  50,  64, 255};
        }
    }

    /* Per-map fog: exponential-squared atmospheric depth cue.
     * Density and color are tuned per map to match the palette.
     * Fog is NOT applied to the viewmodel (it's at arm's length). */
    if (g_fog_ready) {
        float density;
        float fc[4];
        if (g->map_name[0] && strcmp(g->map_name, "dm_arena") == 0) {
            density    = 0.035f;
            fc[0]=0.12f; fc[1]=0.04f; fc[2]=0.03f; fc[3]=1.0f;
        } else if (g->map_name[0] && strcmp(g->map_name, "dm_bunker") == 0) {
            density    = 0.030f;
            fc[0]=0.06f; fc[1]=0.07f; fc[2]=0.05f; fc[3]=1.0f;
        } else if (g->map_name[0] && strcmp(g->map_name, "dm_highrise") == 0) {
            density    = 0.025f;
            fc[0]=0.04f; fc[1]=0.05f; fc[2]=0.09f; fc[3]=1.0f;
        } else if (g->map_name[0] && strcmp(g->map_name, "dm_tower") == 0) {
            density    = 0.032f;
            fc[0]=0.06f; fc[1]=0.05f; fc[2]=0.09f; fc[3]=1.0f;
        } else if (g->map_name[0] && strcmp(g->map_name, "dm_vertigo") == 0) {
            density    = 0.022f;
            fc[0]=0.03f; fc[1]=0.05f; fc[2]=0.06f; fc[3]=1.0f;
        } else {
            density    = 0.028f;
            fc[0]=0.024f; fc[1]=0.027f; fc[2]=0.047f; fc[3]=1.0f;
        }
        SetShaderValue(g_fog_shader, g_fog_loc_density, &density, SHADER_UNIFORM_FLOAT);
        SetShaderValue(g_fog_shader, g_fog_loc_color,   fc,       SHADER_UNIFORM_VEC4);
        BeginShaderMode(g_fog_shader);
    }

    draw_map(g->map);
    draw_entities(g, me ? g->local_player_slot : -1);

    if (g_fog_ready) EndShaderMode();

    /* Viewmodel rendered outside fog — it's at arm's length */
    g_drew_3d_viewmodel = draw_viewmodel_3d(g, me, cam);
    EndMode3D();
}

/* ---- HUD ---- */

/* Viewmodel custom textures — if the user provides a PNG in assets/weapons/,
 * we display it instead of the procedural silhouette. Loaded on demand,
 * checked once per weapon. Globals declared at top of file. */

static Texture2D* get_viewmodel_texture(int weapon_slot) {
    if (weapon_slot < 0 || weapon_slot >= MAX_VIEW_TEX) return NULL;
    if (!g_view_tex_checked[weapon_slot]) {
        g_view_tex_checked[weapon_slot] = true;
        const char* paths[] = {
            "assets/weapons/pistol.png",
            "assets/weapons/shotgun.png",
            "assets/weapons/rocket.png",
            "assets/weapons/rail.png",
            "assets/weapons/slot4.png",
            "assets/weapons/slot5.png",
            "assets/weapons/slot6.png",
            "assets/weapons/slot7.png",
        };
        if (FileExists(paths[weapon_slot])) {
            Image img = LoadImage(paths[weapon_slot]);
            g_view_tex[weapon_slot] = LoadTextureFromImage(img);
            SetTextureFilter(g_view_tex[weapon_slot], TEXTURE_FILTER_POINT);
            UnloadImage(img);
            g_view_tex_loaded[weapon_slot] = true;
            LOG_I("[render] loaded custom viewmodel %s", paths[weapon_slot]);
        }
    }
    if (g_view_tex_loaded[weapon_slot]) return &g_view_tex[weapon_slot];
    return NULL;
}

/* 3D model loader. Tries GLB first, then OBJ, then GLTF, then IQM.
 * Modders drop files at: assets/models/weapons/pistol.glb (or .obj etc).
 * File names: pistol, shotgun, rocket, rail, slot4..slot7. */
static Model* get_viewmodel_3d(int weapon_slot) {
    if (weapon_slot < 0 || weapon_slot >= MAX_VIEW_MODELS) return NULL;
    if (!g_view_model_checked[weapon_slot]) {
        g_view_model_checked[weapon_slot] = true;
        static const char* names[] = {
            "pistol", "shotgun", "rocket", "rail",
            "slot4",  "slot5",   "slot6",  "slot7"
        };
        static const char* exts[] = { ".glb", ".obj", ".gltf", ".iqm", ".m3d", NULL };
        char path[128];
        for (int e = 0; exts[e]; e++) {
            snprintf(path, sizeof(path), "assets/models/weapons/%s%s",
                     names[weapon_slot], exts[e]);
            if (FileExists(path)) {
                Model m = LoadModel(path);
                if (m.meshCount > 0) {
                    /* Apply a shared colormap texture if present. Many asset
                     * packs (Kenney, Quaternius, etc.) ship one texture atlas
                     * shared across all models in the pack, and GLBs reference
                     * it by relative path — which often doesn't resolve when
                     * we load a single GLB out of context. If we find one of
                     * these common names next to the model files, apply it
                     * to every material on the model as the diffuse map. */
                    static const char* atlas_names[] = {
                        "assets/models/weapons/colormap.png",
                        "assets/models/weapons/palette.png",
                        "assets/models/weapons/texture.png",
                        "assets/models/weapons/atlas.png",
                        NULL
                    };
                    for (int a = 0; atlas_names[a]; a++) {
                        if (FileExists(atlas_names[a])) {
                            Texture2D atlas = LoadTexture(atlas_names[a]);
                            for (int mi = 0; mi < m.materialCount; mi++) {
                                m.materials[mi].maps[MATERIAL_MAP_DIFFUSE].texture = atlas;
                            }
                            LOG_I("[render] applied %s to %s (%d materials)",
                                   atlas_names[a], path, m.materialCount);
                            break;
                        }
                    }
                    g_view_model[weapon_slot] = m;
                    g_view_model_loaded[weapon_slot] = true;
                    LOG_I("[render] loaded 3D viewmodel %s (meshes=%d, materials=%d)",
                           path, m.meshCount, m.materialCount);
                } else {
                    /* Load failed but LoadModel still returns a model struct */
                    UnloadModel(m);
                }
                break;
            }
        }
    }
    if (g_view_model_loaded[weapon_slot]) return &g_view_model[weapon_slot];
    return NULL;
}

/* Per-weapon tuning for 3D viewmodel placement. Model files come at arbitrary
 * scales and orientations, so we let each weapon override via these constants.
 * Users can tweak by editing this table — no rebuild of asset needed. */
typedef struct {
    float scale;
    float offset_right;
    float offset_down;
    float offset_forward;
    float yaw_deg;   /* rotation around Y axis */
} ViewmodelXform;

/* Tuned defaults for Kenney's Blaster Kit (CC0) — https://kenney.nl/assets/blaster-kit
 * All weapons in a pack are typically modeled at the same grid scale, so we
 * default to identical transforms across slots. If one specific weapon needs
 * an adjustment, edit just that row.
 *
 * Adjust one value at a time:
 *   - scale too small? Bump from 0.50 → 0.65 → 0.80
 *   - model too far? Reduce offset_forward toward 0.20
 *   - model in your face? Increase offset_forward toward 0.55
 *   - model inside-out / pointed wrong? Try yaw_deg = 180 or 90 or -90
 *   - model on wrong side? Flip sign of offset_right
 */
#define OAS_VIEWMODEL_DEFAULT { 0.50f, 0.22f, -0.22f, 0.35f, 0.0f }

static const ViewmodelXform VIEW_XFORMS[MAX_VIEW_MODELS] = {
    [0] = OAS_VIEWMODEL_DEFAULT,   /* pistol */
    [1] = OAS_VIEWMODEL_DEFAULT,   /* shotgun */
    [2] = OAS_VIEWMODEL_DEFAULT,   /* rocket */
    [3] = OAS_VIEWMODEL_DEFAULT,   /* rail */
    [4] = OAS_VIEWMODEL_DEFAULT,
    [5] = OAS_VIEWMODEL_DEFAULT,
    [6] = OAS_VIEWMODEL_DEFAULT,
    [7] = OAS_VIEWMODEL_DEFAULT,
};

/* Draw the first-person weapon in 3D, attached to the camera.
 * Called inside BeginMode3D / EndMode3D after world rendering.
 * Returns true if a 3D model was rendered (caller can skip the 2D silhouette). */
static bool draw_viewmodel_3d(const Game* g, const OasEntity* me, Camera3D cam) {
    if (!me) return false;
    Model* model = get_viewmodel_3d(me->weapon);
    if (!model) return false;

    /* Camera basis vectors */
    Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, cam.up));
    Vector3 up = Vector3Normalize(Vector3CrossProduct(right, fwd));

    const ViewmodelXform x = VIEW_XFORMS[me->weapon];

    /* Bob from movement */
    float hspeed = sqrtf(me->vel.x * me->vel.x + me->vel.z * me->vel.z);
    float t = (float)GetTime();
    float bob_h = sinf(t * 8.0f) * hspeed * 0.02f;
    float bob_v = fabsf(cosf(t * 8.0f)) * hspeed * 0.02f;

    /* Fire kick: shove model back and down briefly */
    float kick = me->fire_anim > 0 ? me->fire_anim * 0.5f : 0.0f;

    Vector3 pos = cam.position;
    pos = Vector3Add(pos, Vector3Scale(right, x.offset_right + bob_h));
    pos = Vector3Add(pos, Vector3Scale(up,    x.offset_down  - bob_v - kick));
    pos = Vector3Add(pos, Vector3Scale(fwd,   x.offset_forward - kick));

    /* Orient the model so it faces where the camera is looking.
     * raylib's DrawModelEx takes (pos, rotAxis, rotAngleDeg, scale, tint).
     * We rotate around Y by the camera's yaw so the model swings with look. */
    float yaw_deg = -atan2f(fwd.z, fwd.x) * 57.2957795f - 90.0f + x.yaw_deg;

    DrawModelEx(*model, pos, (Vector3){0, 1, 0}, yaw_deg,
                (Vector3){x.scale, x.scale, x.scale}, WHITE);
    return true;
}

/* ----- Procedural viewmodel silhouettes.
 * Each draws at an anchor point representing the muzzle tip; the rest of the
 * weapon extends behind and below into the user's hand.
 * Returns the muzzle screen position so we can anchor the muzzle flash. */

static Vector2 draw_pistol_silhouette(int cx, int cy) {
    /* Muzzle is at cx, cy. Weapon extends left and slightly down. */
    Color hl   = (Color){170, 170, 180, 255};   /* highlight (top edge) */
    Color body = (Color){100, 100, 110, 255};   /* main body */
    Color sh   = (Color){60,  60,  70,  255};   /* shadow (bottom edge) */
    Color grip = (Color){55,  40,  30,  255};   /* wooden grip */
    Color grip_hl = (Color){85, 60, 45, 255};

    /* Slide/barrel (rectangle, 90x22) */
    DrawRectangle(cx - 90, cy - 2,  90, 22, body);
    DrawRectangle(cx - 90, cy - 2,  90, 3,  hl);     /* top highlight */
    DrawRectangle(cx - 90, cy + 17, 90, 3,  sh);     /* bottom shadow */
    DrawRectangle(cx - 12, cy,      12, 18, (Color){30,30,35,255}); /* muzzle darker */

    /* Front sight */
    DrawRectangle(cx - 10, cy - 6, 4, 4, BLACK);
    /* Rear sight */
    DrawRectangle(cx - 75, cy - 5, 5, 3, BLACK);

    /* Trigger guard (circle approximated by rectangles) */
    DrawRectangle(cx - 55, cy + 20, 16, 14, body);
    DrawRectangle(cx - 55, cy + 32, 16, 3, sh);

    /* Grip (angled-ish: drawn as trapezoid via 2 rects) */
    DrawRectangle(cx - 62, cy + 20, 22, 55, grip);
    DrawRectangle(cx - 62, cy + 20, 22, 3,  grip_hl);
    DrawRectangle(cx - 62, cy + 72, 22, 3,  (Color){30, 20, 15, 255});
    /* Grip texture lines */
    for (int i = 0; i < 4; i++) {
        DrawRectangle(cx - 60, cy + 30 + i * 10, 18, 2, (Color){35, 25, 18, 160});
    }

    return (Vector2){(float)cx, (float)(cy + 9)};
}

static Vector2 draw_shotgun_silhouette(int cx, int cy) {
    Color hl = (Color){155, 115, 80, 255};
    Color body = (Color){90, 60, 38, 255};
    Color sh = (Color){50, 30, 18, 255};
    Color metal = (Color){60, 60, 65, 255};
    Color metal_hl = (Color){130, 130, 140, 255};

    /* Twin barrels */
    DrawRectangle(cx - 180, cy - 4, 180, 12, metal);
    DrawRectangle(cx - 180, cy - 4, 180, 3, metal_hl);
    DrawRectangle(cx - 180, cy + 8, 180, 12, metal);
    DrawRectangle(cx - 180, cy + 8, 180, 3, metal_hl);
    DrawRectangle(cx - 180, cy + 17, 180, 3, (Color){30,30,35,255});
    /* Muzzle holes */
    DrawRectangle(cx - 8, cy - 2,  8, 8, BLACK);
    DrawRectangle(cx - 8, cy + 10, 8, 8, BLACK);

    /* Receiver (wooden forend) */
    DrawRectangle(cx - 130, cy + 22, 70, 20, body);
    DrawRectangle(cx - 130, cy + 22, 70, 3,  hl);
    DrawRectangle(cx - 130, cy + 39, 70, 3,  sh);

    /* Trigger area */
    DrawRectangle(cx - 60, cy + 22, 20, 18, metal);
    DrawRectangle(cx - 60, cy + 40, 20, 3,  (Color){30,30,35,255});

    /* Stock (wooden) */
    DrawRectangle(cx - 40, cy + 12, 70, 55, body);
    DrawRectangle(cx - 40, cy + 12, 70, 4,  hl);
    DrawRectangle(cx - 40, cy + 63, 70, 4,  sh);
    /* Stock grain lines */
    for (int i = 0; i < 3; i++) {
        DrawRectangle(cx - 35, cy + 25 + i * 12, 60, 2, (Color){60, 40, 25, 180});
    }

    return (Vector2){(float)cx, (float)(cy + 8)};
}

static Vector2 draw_rocket_silhouette(int cx, int cy) {
    Color body = (Color){85, 45, 35, 255};
    Color hl = (Color){135, 75, 55, 255};
    Color sh = (Color){40, 20, 15, 255};
    Color metal = (Color){70, 70, 75, 255};
    Color metal_hl = (Color){130, 130, 140, 255};

    /* Big tube */
    DrawRectangle(cx - 200, cy - 14, 200, 40, body);
    DrawRectangle(cx - 200, cy - 14, 200, 5, hl);
    DrawRectangle(cx - 200, cy + 21, 200, 5, sh);

    /* Tube rings */
    for (int i = 0; i < 4; i++) {
        DrawRectangle(cx - 180 + i * 45, cy - 14, 3, 40, (Color){30, 15, 10, 255});
    }

    /* Muzzle ring (wider black circle hint) */
    DrawRectangle(cx - 12, cy - 18, 12, 48, metal);
    DrawRectangle(cx - 12, cy - 18, 12, 4,  metal_hl);
    DrawRectangle(cx - 8,  cy - 10, 8,  32, BLACK);   /* hollow */

    /* Grip */
    DrawRectangle(cx - 100, cy + 26, 25, 55, (Color){55, 40, 30, 255});
    DrawRectangle(cx - 100, cy + 26, 25, 3,  (Color){85, 60, 45, 255});

    /* Iron sights on top */
    DrawRectangle(cx - 150, cy - 22, 4, 8, BLACK);
    DrawRectangle(cx - 60,  cy - 20, 4, 6, BLACK);

    return (Vector2){(float)cx, (float)(cy + 6)};
}

static Vector2 draw_rail_silhouette(int cx, int cy) {
    Color body = (Color){45, 70, 100, 255};
    Color hl = (Color){85, 120, 160, 255};
    Color sh = (Color){25, 40, 60, 255};
    Color glow = (Color){120, 200, 255, 200};

    /* Long slender barrel */
    DrawRectangle(cx - 220, cy + 2, 220, 14, body);
    DrawRectangle(cx - 220, cy + 2, 220, 3, hl);
    DrawRectangle(cx - 220, cy + 13, 220, 3, sh);

    /* Glowing energy coils (three along the length) */
    for (int i = 0; i < 3; i++) {
        int gx = cx - 40 - i * 55;
        DrawRectangle(gx, cy - 2, 18, 22, (Color){30, 60, 100, 255});
        DrawRectangle(gx + 2, cy, 14, 4, glow);
        DrawRectangle(gx + 2, cy + 14, 14, 4, glow);
    }

    /* Muzzle — glowing barrel tip */
    DrawRectangle(cx - 8, cy, 8, 18, (Color){20, 30, 50, 255});
    DrawRectangle(cx - 6, cy + 2, 4, 14, glow);

    /* Receiver */
    DrawRectangle(cx - 200, cy + 16, 120, 22, body);
    DrawRectangle(cx - 200, cy + 16, 120, 3, hl);
    DrawRectangle(cx - 200, cy + 35, 120, 3, sh);

    /* Scope */
    DrawRectangle(cx - 170, cy - 14, 70, 16, (Color){30, 30, 35, 255});
    DrawRectangle(cx - 170, cy - 14, 70, 3,  (Color){70, 70, 80, 255});
    DrawRectangle(cx - 165, cy - 10, 4, 8, glow);   /* scope glow */

    /* Grip */
    DrawRectangle(cx - 130, cy + 38, 22, 55, (Color){30, 40, 55, 255});
    DrawRectangle(cx - 130, cy + 38, 22, 3,  hl);

    return (Vector2){(float)cx, (float)(cy + 9)};
}

static Vector2 draw_machinegun_silhouette(int cx, int cy) {
    Color body   = (Color){55, 58, 52, 255};
    Color hl     = (Color){110, 115, 105, 255};
    Color sh     = (Color){28, 30, 25, 255};
    Color heat   = (Color){200, 130, 40, 200};

    /* Barrel shroud — vented cylinder look */
    DrawRectangle(cx - 230, cy + 1,  230, 20, body);
    DrawRectangle(cx - 230, cy + 1,  230, 3,  hl);
    DrawRectangle(cx - 230, cy + 18, 230, 3,  sh);
    /* Vent slots */
    for (int i = 0; i < 6; i++) {
        DrawRectangle(cx - 220 + i * 32, cy + 5, 10, 11, (Color){18, 18, 16, 255});
    }

    /* Heat glow at muzzle */
    DrawRectangle(cx - 10, cy - 1, 10, 24, (Color){40, 30, 20, 255});
    DrawRectangle(cx - 8,  cy + 2, 5,  18, heat);

    /* Receiver / body below barrel */
    DrawRectangle(cx - 190, cy + 21, 150, 26, body);
    DrawRectangle(cx - 190, cy + 21, 150, 3,  hl);

    /* Ammo box on the left side */
    DrawRectangle(cx - 170, cy + 44, 45, 30, (Color){70, 65, 45, 255});
    DrawRectangle(cx - 170, cy + 44, 45, 3,  (Color){110, 100, 65, 255});
    DrawRectangle(cx - 155, cy + 48, 16, 4,  (Color){220, 200, 80, 180});  /* rounds peek */

    /* Pistol grip */
    DrawRectangle(cx - 110, cy + 44, 22, 55, (Color){42, 40, 35, 255});
    DrawRectangle(cx - 110, cy + 44, 22, 3,  (Color){72, 68, 60, 255});

    return (Vector2){(float)cx, (float)(cy + 10)};
}

static void draw_viewmodel(const Game* g, const OasEntity* me, int sw, int sh) {
    const WeaponDef* w = weapons_get(g, me->weapon);
    if (!w) return;

    /* If a real 3D model was just rendered in the world pass, don't draw
     * the 2D silhouette over the top of it. The 3D model IS the viewmodel. */
    if (g_drew_3d_viewmodel) return;

    /* Bob from movement */
    float speed = sqrtf(me->vel.x * me->vel.x + me->vel.z * me->vel.z);
    float t = (float)GetTime();
    float bob_x = sinf(t * 8.0f) * speed * 2.0f;
    float bob_y = fabsf(cosf(t * 8.0f)) * speed * 2.0f;

    /* Fire kick: push the weapon down+right briefly */
    float kick_y = me->fire_anim > 0 ? me->fire_anim * 80.0f : 0;
    float kick_x = me->fire_anim > 0 ? me->fire_anim * 30.0f : 0;

    /* Anchor: right-center of screen, muzzle pointing into the scene */
    int cx = sw / 2 + 220 + (int)bob_x + (int)kick_x;
    int cy = sh - 140 + (int)bob_y + (int)kick_y;

    /* If a custom PNG is available, draw that instead of the silhouette */
    Texture2D* custom = get_viewmodel_texture(me->weapon);
    Vector2 muzzle;

    if (custom) {
        /* Draw the PNG anchored so its right edge sits at cx.
         * Expected to be ~240x120 but we scale if it's different. */
        float scale = 1.0f;
        int draw_w = (int)(custom->width * scale);
        int draw_h = (int)(custom->height * scale);
        DrawTexturePro(*custom,
                       (Rectangle){0, 0, (float)custom->width, (float)custom->height},
                       (Rectangle){(float)(cx - draw_w), (float)(cy - draw_h/2),
                                   (float)draw_w, (float)draw_h},
                       (Vector2){0, 0}, 0.0f, WHITE);
        muzzle = (Vector2){(float)cx, (float)cy};
    } else {
        /* Procedural silhouette per weapon */
        switch (me->weapon) {
            case 0:  muzzle = draw_pistol_silhouette(cx, cy); break;
            case 1:  muzzle = draw_shotgun_silhouette(cx, cy); break;
            case 2:  muzzle = draw_rocket_silhouette(cx, cy); break;
            case 3:  muzzle = draw_rail_silhouette(cx, cy); break;
            case 4:  muzzle = draw_machinegun_silhouette(cx, cy); break;
            default: muzzle = (Vector2){(float)cx, (float)cy}; break;
        }
    }

    /* Muzzle flash — larger/smaller depending on weapon */
    if (me->fire_anim > 0) {
        float a = me->fire_anim / 0.08f;
        float flash_size = 64.0f;
        Color flash_col = (Color){255, 240, 150, (unsigned char)(220 * a)};
        if (me->weapon == 1)       flash_size = 96.0f;   /* shotgun: bigger */
        else if (me->weapon == 2)  flash_size = 110.0f;  /* rocket: huge */
        else if (me->weapon == 3)  {
            flash_size = 80.0f;
            flash_col = (Color){140, 220, 255, (unsigned char)(220 * a)};   /* rail: blue */
        }
        DrawTexturePro(tex_muzzle,
                       (Rectangle){0, 0, (float)tex_muzzle.width, (float)tex_muzzle.height},
                       (Rectangle){muzzle.x, muzzle.y,
                                   flash_size, flash_size * 0.85f},
                       (Vector2){flash_size * 0.5f, flash_size * 0.425f}, 0.0f,
                       flash_col);
    }
}

void render_hud(const Game* g) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    const OasEntity* me = (g->local_player_slot >= 0)
        ? game_player_entity((Game*)g, g->local_player_slot) : NULL;

    /* Low-health vignette: red bleed on screen edges below 35 HP. */
    if (me && me->health > 0 && me->health <= 35) {
        float danger = 1.0f - (float)me->health / 35.0f;
        /* Pulse speed increases as health drops */
        float pulse = 0.55f + 0.45f * sinf((float)GetTime() * (3.0f + danger * 5.0f));
        unsigned char va = (unsigned char)(danger * pulse * 160.0f);
        Color vc = {160, 10, 10, va};
        Color vt = {vc.r, vc.g, vc.b, 0};
        int vw = sw / 3, vh = sh / 3;
        DrawRectangleGradientH(0,      0, vw, sh, vc, vt);
        DrawRectangleGradientH(sw-vw,  0, vw, sh, vt, vc);
        DrawRectangleGradientV(0,      0, sw, vh, vc, vt);
        DrawRectangleGradientV(0, sh-vh, sw, vh, vt, vc);
    }

    /* Pain overlay */
    if (g->pain_flash > 0) {
        unsigned char a = (unsigned char)oas_clampf(g->pain_flash / 0.3f * 120.0f, 0, 120);
        DrawRectangle(0, 0, sw, sh, (Color){200, 30, 30, a});
    }

    /* Directional damage indicator — red arc on screen edge pointing at attacker.
     * Maps the world-space hit direction to a compass angle relative to player
     * facing, then draws a red wedge on the corresponding screen edge. */
    if (me && g->last_hit_timer > 0) {
        float fade = g->last_hit_timer / 0.8f;
        unsigned char da = (unsigned char)(200.0f * fade);

        /* Player facing in XZ */
        float pfy = cosf(me->yaw), pfx = -sinf(me->yaw);  /* forward in world XZ */
        float prx =  pfy, prz = -pfx;   /* right = rotate fwd 90° */

        /* Project hit_dir onto forward and right */
        float dot_f = g->last_hit_dir.x * pfx + g->last_hit_dir.y * pfy;
        float dot_r = g->last_hit_dir.x * prx + g->last_hit_dir.y * prz;

        /* Angle of hit relative to player facing (0=front, pi=back) */
        float angle = atan2f(dot_r, dot_f);   /* screen angle: 0=top, pi/2=right */

        /* Arc center on screen edge in hit direction */
        int cx = sw / 2 + (int)(sinf(angle) * (float)(sw / 2 - 90));
        int cy = sh / 2 - (int)(cosf(angle) * (float)(sh / 2 - 90));

        /* Draw a thick red arc: several overlapping rectangles forming a wedge */
        int arc_size = 80;
        for (int r = 14; r >= 0; r--) {
            unsigned char aa = (unsigned char)(da * (1.0f - (float)r / 14.0f));
            DrawCircle(cx, cy, (float)(arc_size - r * 3), (Color){220, 30, 30, aa});
        }
    }

    /* Quad Damage active: electric blue vignette edges + "QUAD x4" label */
    if (g->local_player_slot >= 0 && g->quad_time[g->local_player_slot] > 0.0f) {
        float qt = g->quad_time[g->local_player_slot];
        float pulse = 0.6f + 0.4f * sinf((float)GetTime() * 6.0f);
        /* Low < 5s: flash to warn expiry */
        if (qt < 5.0f) pulse = (sinf((float)GetTime() * 12.0f) > 0.0f) ? 1.0f : 0.3f;
        unsigned char qa = (unsigned char)(80.0f * pulse);
        /* Blue edge vignette — four thin rectangles */
        DrawRectangle(0,      0,      sw, 6,  (Color){80, 160, 255, qa});
        DrawRectangle(0,      sh - 6, sw, 6,  (Color){80, 160, 255, qa});
        DrawRectangle(0,      0,      6,  sh, (Color){80, 160, 255, qa});
        DrawRectangle(sw - 6, 0,      6,  sh, (Color){80, 160, 255, qa});
        /* Label */
        const char* ql = TextFormat("QUAD x4  %.0fs", qt);
        int qw = MeasureText(ql, 22);
        DrawText(ql, sw / 2 - qw / 2, 30, 22, (Color){80, 200, 255, (unsigned char)(200 * pulse)});
    }

    /* Rail discharge flash — blue-white screen tint so the shot reads in first person */
    if (me && me->weapon == 3 && me->fire_anim > 0) {
        float t = me->fire_anim / 0.14f;
        unsigned char a = (unsigned char)(150.0f * t);
        DrawRectangle(0, 0, sw, sh, (Color){160, 220, 255, a});
    }

    /* Viewmodel */
    if (me && !(me->flags & EF_DEAD)) draw_viewmodel(g, me, sw, sh);

    /* Crosshair — gap widens with speed, firing, and hit confirmation */
    {
        Color cross = (Color){255, 255, 255, 200};
        int gap = 4;
        int arm = 8;
        if (me && !(me->flags & EF_DEAD)) {
            /* Movement spread */
            float hspd = sqrtf(me->vel.x * me->vel.x + me->vel.z * me->vel.z);
            int spd_gap = (int)(hspd * 1.8f);
            if (spd_gap > 14) spd_gap = 14;
            gap += spd_gap;
            /* Recoil spread — expands on fire, decays with fire_anim */
            if (me->fire_anim > 0) {
                float fa = me->fire_anim / 0.14f;  /* 0..1 normalized */
                if (fa > 1.0f) fa = 1.0f;
                gap += (int)(fa * 10.0f);
            }
        }
        /* Hit flash: turn red and briefly thicken arms */
        if (g->hit_flash > 0) {
            float hf = g->hit_flash / 0.15f;
            cross = (Color){255, (unsigned char)(80 + 120 * (1.0f - hf)), 80, 255};
            gap += (int)(hf * 4.0f);
            arm += (int)(hf * 3.0f);
        }
        DrawLine(sw/2 - gap - arm, sh/2, sw/2 - gap, sh/2, cross);
        DrawLine(sw/2 + gap,       sh/2, sw/2 + gap + arm, sh/2, cross);
        DrawLine(sw/2, sh/2 - gap - arm, sw/2, sh/2 - gap,       cross);
        DrawLine(sw/2, sh/2 + gap,       sw/2, sh/2 + gap + arm, cross);
    }

    /* Stats (bottom left) — progress bars + numeric values */
    if (me) {
        int bx = 16, by = sh - 76;
        int bw = 200, bh = 20;
        int hp  = me->health > 0 ? me->health : 0;
        int ar  = me->armor;

        /* Background panel */
        DrawRectangle(bx - 4, by - 4, bw + 8, bh * 2 + 36, (Color){0, 0, 0, 150});
        DrawRectangleLines(bx - 4, by - 4, bw + 8, bh * 2 + 36, (Color){255, 255, 255, 30});

        /* Health bar */
        Color hpc = hp > 50 ? (Color){60, 210, 70, 255}
                  : hp > 25 ? (Color){240, 190, 40, 255}
                  :           (Color){230, 50,  50, 255};
        int hp_fill = (int)(bw * oas_clampf((float)hp / 100.0f, 0, 1));
        /* Over-100 HP (Mega Health) bar extends in brighter green */
        int mh_fill = 0;
        if (hp > 100) {
            hp_fill = bw;
            mh_fill = (int)(bw * oas_clampf((float)(hp - 100) / 50.0f, 0, 1));
        }
        DrawRectangle(bx, by, bw, bh, (Color){20, 20, 20, 200});
        DrawRectangle(bx, by, hp_fill, bh, hpc);
        if (mh_fill > 0)
            DrawRectangle(bx, by, mh_fill, bh, (Color){80, 255, 160, 200});
        DrawRectangleLines(bx, by, bw, bh, (Color){255, 255, 255, 60});
        DrawText(TextFormat("HP %d", hp), bx + 4, by + 2, 16, WHITE);

        /* Armor bar */
        int ar_fill = (int)(bw * oas_clampf((float)ar / 100.0f, 0, 1));
        DrawRectangle(bx, by + bh + 6, bw, bh, (Color){20, 20, 20, 200});
        DrawRectangle(bx, by + bh + 6, ar_fill, bh, (Color){80, 160, 240, 255});
        DrawRectangleLines(bx, by + bh + 6, bw, bh, (Color){255, 255, 255, 60});
        DrawText(TextFormat("AR %d", ar), bx + 4, by + bh + 8, 16, WHITE);

        /* Weapon + ammo (bottom right) */
        const WeaponDef* w = weapons_get(g, me->weapon);
        if (w) {
            int wx = sw - 240, wy = sh - 58;
            DrawRectangle(wx, wy, 220, 38, (Color){0, 0, 0, 140});
            DrawRectangleLines(wx, wy, 220, 38, (Color){255, 255, 255, 50});
            DrawText(w->name, wx + 10, wy + 10, 18, WHITE);
            DrawText(TextFormat("%d", me->ammo[me->weapon]),
                     wx + 160, wy + 4, 30, (Color){255, 220, 80, 255});
        }

        /* Weapon slots bar */
        int bar_x = sw/2 - (weapons_count(g) * 48) / 2;
        for (int i = 0; i < weapons_count(g); i++) {
            const WeaponDef* ww = weapons_get(g, i);
            if (!ww) continue;
            Color bg = (me->weapon == i) ? (Color){255, 220, 80, 220} : (Color){0, 0, 0, 140};
            Color fg = (me->weapon == i) ? BLACK : (me->ammo[i] > 0 ? WHITE : (Color){100, 100, 100, 200});
            DrawRectangle(bar_x + i * 48, sh - 96, 44, 32, bg);
            DrawRectangleLines(bar_x + i * 48, sh - 96, 44, 32, (Color){255, 255, 255, 80});
            DrawText(TextFormat("%d", i + 1), bar_x + i * 48 + 6, sh - 92, 14, fg);
            DrawText(TextFormat("%d", me->ammo[i]), bar_x + i * 48 + 18, sh - 84, 12, fg);
        }

        /* Death overlay */
        if (me->flags & EF_DEAD) {
            DrawRectangle(0, 0, sw, sh, (Color){0, 0, 0, 120});
            const char* msg = "YOU DIED";
            int mw = MeasureText(msg, 60);
            DrawText(msg, sw/2 - mw/2, sh/2 - 80, 60, (Color){240, 80, 80, 255});
            const char* sub = TextFormat("Respawning in %.1f...",
                me->respawn_timer > 0 ? me->respawn_timer : 0);
            int mw2 = MeasureText(sub, 24);
            DrawText(sub, sw/2 - mw2/2, sh/2 - 10, 24, (Color){220, 220, 220, 220});
        }
    }

    /* Scoreboard (top right) — team or individual based on mode */
    int syt = 16;
    bool team_mode = (g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF);
    if (team_mode) {
        DrawRectangle(sw - 220, syt - 4, 200, 60, (Color){0, 0, 0, 160});
        DrawText("Team Score", sw - 210, syt, 16, (Color){255, 220, 80, 255});
        syt += 22;
        DrawText(TextFormat("RED   %3d",  g->team_score[1]), sw - 210, syt, 18, (Color){230, 80, 80, 255});
        syt += 20;
        DrawText(TextFormat("BLUE  %3d",  g->team_score[2]), sw - 210, syt, 18, (Color){80, 140, 240, 255});
        syt += 24;
    } else {
        DrawRectangle(sw - 220, syt - 4, 200, OAS_MAX_PLAYERS * 18 + 30, (Color){0, 0, 0, 140});
        DrawText("Scores", sw - 210, syt, 16, (Color){255, 220, 80, 255});
        syt += 22;
        for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
            if (!g->player_connected[i]) continue;
            Color nc = (i == g->local_player_slot) ? (Color){255, 220, 80, 255} : WHITE;
            DrawText(TextFormat("%-14s %3d", g->player_names[i], g->score[i]),
                     sw - 210, syt, 14, nc);
            syt += 18;
        }
    }

    /* CTF flag status (top-left) — shows each flag's state and carrier */
    if (g->mode == OAS_MODE_CTF) {
        int fx = 16, fy = sh / 2 - 60;
        DrawRectangle(fx, fy, 200, 104, (Color){0, 0, 0, 160});
        DrawText("Flags", fx + 8, fy + 6, 16, (Color){255, 220, 80, 255});
        for (int t = 1; t <= 2; t++) {
            int row_y = fy + 28 + (t - 1) * 38;
            Color tc = (t == 1) ? (Color){230, 80, 80, 255} : (Color){80, 140, 240, 255};
            const char* label = (t == 1) ? "RED" : "BLUE";
            DrawText(label, fx + 8, row_y, 18, tc);

            const char* state;
            int carrier = g->flag_carrier[t];
            if (carrier >= 0 && carrier < OAS_MAX_PLAYERS) {
                state = TextFormat("TAKEN by %s", g->player_names[carrier]);
            } else if (g->flag_ent_slot[t] >= 0) {
                OasEntity* fe = (OasEntity*)&g->ents[g->flag_ent_slot[t]];
                if (fe->flags & EF_FLAG_DROPPED) {
                    state = TextFormat("DROPPED (%ds)", (int)g->flag_return_timer[t]);
                } else {
                    state = "AT BASE";
                }
            } else {
                state = "???";
            }
            DrawText(state, fx + 60, row_y + 2, 14, WHITE);
        }
    }

    /* CTF announcements (mid-top, big) */
    if (g->mode == OAS_MODE_CTF && g->ctf_announce_timer > 0 && g->ctf_announce[0]) {
        int tw_a = MeasureText(g->ctf_announce, 28);
        unsigned char a = (unsigned char)oas_clampf(g->ctf_announce_timer * 80.0f, 0, 255);
        DrawRectangle(sw/2 - tw_a/2 - 20, 70, tw_a + 40, 38, (Color){0, 0, 0, (unsigned char)(a / 2)});
        DrawText(g->ctf_announce, sw/2 - tw_a/2, 76, 28, (Color){255, 230, 100, a});
    }

    /* "You have the flag!" indicator for carrier */
    if (g->mode == OAS_MODE_CTF && g->local_player_slot >= 0) {
        int mytm = g->player_teams[g->local_player_slot];
        int enemy = (mytm == 1) ? 2 : 1;
        if (g->flag_carrier[enemy] == g->local_player_slot) {
            const char* hint = "RETURN THE FLAG TO YOUR BASE!";
            int thw = MeasureText(hint, 20);
            DrawRectangle(sw/2 - thw/2 - 12, sh - 90, thw + 24, 28, (Color){0, 0, 0, 180});
            DrawText(hint, sw/2 - thw/2, sh - 86, 20, (Color){255, 220, 80, 255});
        }
    }

    /* Kill feed (top center-left) */
    int kfy = 16;
    for (int k = 0; k < g->killlog_count; k++) {
        if (g->killlog[k].time <= 0) continue;
        unsigned char a = (unsigned char)oas_clampf(g->killlog[k].time * 60.0f, 0, 255);
        const char* att  = g->killlog[k].attacker;
        const char* vic  = g->killlog[k].victim;
        if (att[0]) {
            const WeaponDef* wd = weapons_get((Game*)g, g->killlog[k].weapon);
            const char* wn = wd ? wd->name : "?";
            char mid[48]; snprintf(mid, sizeof(mid), "  [%s]  ", wn);
            /* Measure total for centering */
            int tw = MeasureText(att, 15) + MeasureText(mid, 15) + MeasureText(vic, 15);
            int cx = sw/2 - tw/2;
            DrawRectangle(cx - 6, kfy, tw + 12, 22, (Color){0, 0, 0, a / 2});
            DrawText(att, cx, kfy + 3, 15, (Color){255, 220, 80, a});
            cx += MeasureText(att, 15);
            DrawText(mid, cx, kfy + 3, 15, (Color){160, 160, 180, a});
            cx += MeasureText(mid, 15);
            DrawText(vic, cx, kfy + 3, 15, (Color){255, 255, 255, a});
        } else {
            char buf[96]; snprintf(buf, sizeof(buf), "%s  died", vic);
            int tw = MeasureText(buf, 15);
            int cx = sw/2 - tw/2;
            DrawRectangle(cx - 6, kfy, tw + 12, 22, (Color){0, 0, 0, a / 2});
            DrawText(buf, cx, kfy + 3, 15, (Color){200, 200, 200, a});
        }
        kfy += 26;
    }

    /* Top center: mode label */
    const char* mode_label = "ARENA";
    if      (g->mode == OAS_MODE_TDM) mode_label = "TEAM DEATHMATCH";
    else if (g->mode == OAS_MODE_CTF) mode_label = "CAPTURE THE FLAG";
    else if (g->mode == OAS_MODE_SANDBOX) mode_label = "SANDBOX";
    /* Time remaining if time_limit is set, else just frag-limit */
    if (g->time_limit > 0.0f) {
        float remaining = g->time_limit - g->round_time;
        if (remaining < 0) remaining = 0;
        int mins = (int)(remaining / 60.0f);
        int secs = (int)remaining % 60;
        DrawText(TextFormat("%s · First to %d · %d:%02d",
                            mode_label, g->frag_limit, mins, secs),
                 sw/2 - 160, sh - 22, 16, (Color){180, 180, 200, 200});
    } else {
        DrawText(TextFormat("%s · First to %d", mode_label, g->frag_limit),
                 sw/2 - 100, sh - 22, 16, (Color){180, 180, 200, 200});
    }

    /* Kill confirmation + streak label — pops in on first frame, fades out */
    if (g->kill_confirm_timer > 0) {
        float t = g->kill_confirm_timer / 0.6f;  /* 1→0 over lifetime */
        unsigned char a = (unsigned char)(255.0f * t);
        const char* msg;
        switch (g->kill_streak_count) {
            case 1:  msg = "FRAG!";         break;
            case 2:  msg = "DOUBLE KILL!";  break;
            case 3:  msg = "MULTI KILL!";   break;
            case 4:  msg = "ULTRA KILL!";   break;
            default: msg = "MONSTER KILL!"; break;
        }
        /* Scale: starts at 1.5× on kill (t≈1), settles to 1.0× quickly */
        float scale = 1.0f + 0.5f * t * t;
        int fs = (int)(36.0f * scale);
        if (fs < 12) fs = 12;
        int kw = MeasureText(msg, fs);
        int ky = sh / 2 - 130 - (int)((scale - 1.0f) * 20.0f);
        DrawText(msg, sw/2 - kw/2, ky, fs, (Color){255, 220, 80, a});
    }

    /* Large announcer text — FIRST BLOOD, KILLING SPREE, DOUBLE KILL, FIGHT! etc. */
    if (g->announcer_timer > 0) {
        float at = g->announcer_timer / 2.5f;  /* 1.0 → 0.0 over lifetime */
        unsigned char alpha;
        float scale;
        if (at > 0.9f) {
            /* pop-in: first 0.25 s — scales 1.5→1.0, fades in */
            float k = (1.0f - at) / 0.1f;
            scale = 1.5f - 0.5f * k;
            alpha = (unsigned char)(255.0f * k);
        } else if (at > 0.2f) {
            scale = 1.0f;
            alpha = 255;
        } else {
            /* fade-out: last 0.5 s */
            scale = 1.0f;
            alpha = (unsigned char)(255.0f * (at / 0.2f));
        }
        int fs = (int)(64.0f * scale);
        if (fs < 12) fs = 12;
        int aw = MeasureText(g->announcer_text, fs);
        int ay = sh / 3 - fs / 2;
        Color ac = g->announcer_color;
        ac.a = alpha;
        /* Drop shadow */
        DrawText(g->announcer_text, sw/2 - aw/2 + 2, ay + 2, fs, (Color){0, 0, 0, alpha / 2});
        DrawText(g->announcer_text, sw/2 - aw/2, ay, fs, ac);
    }

    /* Floating damage numbers */
    if (g_last_cam_valid) {
        for (int i = 0; i < g->dmg_number_count; i++) {
            const DmgNumber* dn = &g->dmg_numbers[i];
            if (dn->timer <= 0) continue;
            float t = dn->timer / 1.2f;
            unsigned char a = (unsigned char)(220.0f * t);
            int fs = 14 + (int)(10.0f * t);
            const char* txt = TextFormat("%d", dn->value);
            Vector2 sp = GetWorldToScreen(dn->pos, g_last_cam);
            int tw = MeasureText(txt, fs);
            DrawText(txt, (int)sp.x - tw/2, (int)sp.y, fs, (Color){255, 220, 60, a});
        }
    }

    DrawFPS(sw - 90, sh - 22);

    /* ========= Death / respawn overlay ========= */
    {
        const OasEntity* me_ent = (g->local_player_slot >= 0)
            ? (const OasEntity*)game_player_entity((Game*)g, g->local_player_slot)
            : NULL;
        if (me_ent && (me_ent->flags & EF_DEAD) && !g->match_ended) {
            /* Dark translucent band across the middle */
            int band_h = 140;
            int band_y = sh / 2 - band_h / 2;
            DrawRectangle(0, band_y, sw, band_h, (Color){0, 0, 0, 150});
            DrawRectangle(0, band_y, sw, 3, (Color){200, 60, 60, 220});
            DrawRectangle(0, band_y + band_h - 3, sw, 3, (Color){200, 60, 60, 220});

            const char* dead = "YOU ARE DEAD";
            int dw = MeasureText(dead, 40);
            DrawText(dead, sw/2 - dw/2, band_y + 10, 40, (Color){255, 120, 120, 255});

            /* "Killed by X with Y" */
            static const char* wnames[] = {"pistol", "shotgun", "rockets", "rails"};
            char buf[160];
            if (g->last_killer_slot >= 0 && g->last_killer_slot < OAS_MAX_PLAYERS) {
                int w = g->last_killer_weapon;
                const char* wn = (w >= 0 && w < 4) ? wnames[w] : "something";
                snprintf(buf, sizeof(buf), "Killed by %s (%s)",
                         g->player_names[g->last_killer_slot], wn);
            } else {
                snprintf(buf, sizeof(buf), "You died");
            }
            int bw = MeasureText(buf, 20);
            DrawText(buf, sw/2 - bw/2, band_y + 58, 20, WHITE);

            /* Respawn countdown */
            float remaining = me_ent->respawn_timer;
            if (remaining < 0) remaining = 0;
            char rs[64];
            snprintf(rs, sizeof(rs), "Respawning in %.1f", remaining);
            int rw_ = MeasureText(rs, 18);
            DrawText(rs, sw/2 - rw_/2, band_y + 90, 18, (Color){255, 220, 100, 255});
            /* Countdown bar */
            float tbar = remaining / 1.5f;
            if (tbar > 1) tbar = 1;
            if (tbar < 0) tbar = 0;
            int bar_w = 300;
            int bx = sw/2 - bar_w/2;
            int by = band_y + 115;
            DrawRectangle(bx, by, bar_w, 6, (Color){60, 60, 70, 200});
            DrawRectangle(bx, by, (int)(bar_w * (1.0f - tbar)), 6,
                          (Color){255, 220, 80, 255});
        }
    }

    /* ========= Chat HUD ========= */
    {
        /* Chat log — bottom-left, stacked from bottom up */
        int cx = 16;
        int cy_base = sh - 130;          /* log rises from here */
        int line_h = 20;
        int visible_rows = 0;
        /* Count rows to display (skip fully faded ones when chat is closed) */
        for (int i = 0; i < g->chat_log_count; i++) {
            if (!g->chat_open && g->chat_log[i].time <= 0) continue;
            visible_rows++;
        }
        if (visible_rows > 8) visible_rows = 8;

        int row_y = cy_base - visible_rows * line_h;
        for (int i = 0; i < g->chat_log_count; i++) {
            float tm = g->chat_log[i].time;
            if (!g->chat_open && tm <= 0) continue;
            /* Fade out in the last 2 seconds unless chat is open */
            unsigned char alpha = 255;
            if (!g->chat_open && tm < 2.0f) {
                alpha = (unsigned char)(tm / 2.0f * 255.0f);
            }
            Color bg = (Color){0, 0, 0, (unsigned char)(alpha / 2)};
            int tw = MeasureText(g->chat_log[i].text, 16);
            DrawRectangle(cx - 4, row_y, tw + 10, line_h, bg);
            /* Team color tint for sender name */
            Color txt = (g->chat_log[i].team == 1) ? (Color){255, 140, 130, alpha} :
                        (g->chat_log[i].team == 2) ? (Color){130, 190, 255, alpha} :
                                                     (Color){255, 255, 255, alpha};
            DrawText(g->chat_log[i].text, cx, row_y + 2, 16, txt);
            row_y += line_h;
        }

        /* Active input bar — above the crosshair area */
        if (g->chat_open) {
            const char* prompt = g->chat_team_only ? "TEAM SAY:" : "SAY:";
            int py = sh - 100;
            int pw = 700;
            int px = sw/2 - pw/2;
            DrawRectangle(px, py, pw, 32, (Color){0, 0, 0, 200});
            DrawRectangleLines(px, py, pw, 32, (Color){255, 220, 80, 255});
            int prompt_w = MeasureText(prompt, 20);
            Color prompt_col = g->chat_team_only
                ? (Color){130, 190, 255, 255}
                : (Color){255, 220, 80, 255};
            DrawText(prompt, px + 10, py + 6, 20, prompt_col);
            DrawText(g->chat_input, px + 12 + prompt_w + 8, py + 6, 20, WHITE);
            /* Blinking cursor */
            if (((int)(GetTime() * 2.0f)) & 1) {
                int txt_w = MeasureText(g->chat_input, 20);
                DrawRectangle(px + 12 + prompt_w + 8 + txt_w + 2, py + 6, 2, 20,
                              (Color){255, 220, 80, 255});
            }
            DrawText("[Enter] send   [Esc] cancel",
                     px + pw - 220, py + 38, 14, (Color){180, 180, 200, 200});
        }
    }

    /* ========= Match end overlay ========= */
    if (g->match_ended) {
        /* Fade-in dark background */
        float a_fade = oas_clampf(g->match_end_timer / 0.5f, 0, 1);
        DrawRectangle(0, 0, sw, sh, (Color){0, 0, 0, (unsigned char)(160 * a_fade)});

        /* Big headline */
        const char* headline;
        Color hl_col;
        char buf[128];
        if (g->winner_team == 1) {
            headline = "RED TEAM WINS!";
            hl_col = (Color){255, 100, 90, 255};
        } else if (g->winner_team == 2) {
            headline = "BLUE TEAM WINS!";
            hl_col = (Color){100, 160, 255, 255};
        } else if (g->winner_slot >= 0 && g->winner_slot < OAS_MAX_PLAYERS) {
            snprintf(buf, sizeof(buf), "%s WINS!", g->player_names[g->winner_slot]);
            headline = buf;
            hl_col = (Color){255, 220, 80, 255};
        } else {
            headline = "MATCH OVER";
            hl_col = WHITE;
        }
        /* Scale in effect for the first 0.6s */
        float scale_t = oas_clampf(g->match_end_timer / 0.6f, 0, 1);
        int font_size = (int)(64 * (0.8f + 0.2f * scale_t));
        int hw = MeasureText(headline, font_size);
        DrawText(headline, sw/2 - hw/2, sh/2 - 180, font_size, hl_col);

        /* "Final Scores" panel — tall enough for header, all players, countdown, buttons */
        int px = sw/2 - 240, py = sh/2 - 120;
        int panel_h = 330;
        DrawRectangle(px, py, 480, panel_h, (Color){20, 20, 30, (unsigned char)(220 * a_fade)});
        DrawRectangleLines(px, py, 480, panel_h, (Color){120, 120, 140, (unsigned char)(200 * a_fade)});
        DrawText("FINAL SCORES", px + 16, py + 12, 20, (Color){255, 220, 80, 255});

        int row_y = py + 48;
        bool team_mode = (g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF);
        if (team_mode) {
            DrawText("RED TEAM",  px + 20, row_y, 22, (Color){230, 80, 70, 255});
            DrawText(TextFormat("%d", g->team_score[1]), px + 370, row_y, 22, (Color){230, 80, 70, 255});
            row_y += 32;
            DrawText("BLUE TEAM", px + 20, row_y, 22, (Color){80, 150, 240, 255});
            DrawText(TextFormat("%d", g->team_score[2]), px + 370, row_y, 22, (Color){80, 150, 240, 255});
            row_y += 40;
            DrawText("Players:", px + 16, row_y, 16, (Color){180, 180, 200, 255});
            row_y += 22;
            for (int i = 0; i < OAS_MAX_PLAYERS && row_y < py + 220; i++) {
                if (!g->player_connected[i]) continue;
                Color tc = (g->player_teams[i] == 1)
                    ? (Color){230, 130, 120, 255}
                    : (g->player_teams[i] == 2)
                        ? (Color){130, 180, 240, 255}
                        : WHITE;
                DrawText(TextFormat("%-18s %3d", g->player_names[i], g->score[i]),
                         px + 20, row_y, 15, tc);
                row_y += 18;
            }
        } else {
            /* FFA: header row */
            DrawText("#",    px + 20,  row_y, 14, (Color){180,180,200,200});
            DrawText("Name", px + 44,  row_y, 14, (Color){180,180,200,200});
            DrawText("K",    px + 310, row_y, 14, (Color){180,180,200,200});
            DrawText("D",    px + 355, row_y, 14, (Color){180,180,200,200});
            DrawText("K/D",  px + 395, row_y, 14, (Color){180,180,200,200});
            row_y += 20;

            bool shown[OAS_MAX_PLAYERS] = {0};
            for (int rank = 0; rank < OAS_MAX_PLAYERS && row_y < py + 230; rank++) {
                int best = -1, best_s = -99999;
                for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
                    if (shown[i] || !g->player_connected[i]) continue;
                    if (g->score[i] > best_s) { best_s = g->score[i]; best = i; }
                }
                if (best < 0) break;
                shown[best] = true;
                Color c = (rank == 0) ? (Color){255, 220, 80, 255} : WHITE;
                if (best == g->local_player_slot) c = (Color){100, 255, 150, 255};
                int kills  = g->score[best]  > 0 ? g->score[best]  : 0;
                int deaths = g->deaths[best] > 0 ? g->deaths[best] : 0;
                float kd = deaths > 0 ? (float)kills / (float)deaths : (float)kills;
                DrawText(TextFormat("%d", rank + 1),          px + 20,  row_y, 16, c);
                DrawText(g->player_names[best],               px + 44,  row_y, 16, c);
                DrawText(TextFormat("%d",  kills),            px + 310, row_y, 16, c);
                DrawText(TextFormat("%d",  deaths),           px + 355, row_y, 16, c);
                DrawText(TextFormat("%.2f", kd),              px + 390, row_y, 16, c);
                row_y += 22;
            }
        }

        /* Countdown and next map */
        float remaining = 8.0f - g->match_end_timer;
        if (remaining < 0) remaining = 0;
        char hint[128];
        const char* next_map_hint = g->map_name;
        if (g->matches_on_map + 1 >= OAS_MATCHES_PER_MAP) {
            static const char* ffa_rot[] = { "dm_highrise", "dm_bunker", "dm_tower", "dm_arena", "dm_vertigo", NULL };
            static const char* tdm_rot[] = { "dm_highrise", "dm_bunker", "dm_tower", "dm_arena", "dm_vertigo", NULL };
            static const char* ctf_rot[] = { "ctf_twin", NULL };
            const char* const* rot = ffa_rot;
            if (g->mode == OAS_MODE_TDM) rot = tdm_rot;
            else if (g->mode == OAS_MODE_CTF) rot = ctf_rot;
            int n = 0; while (rot[n]) n++;
            if (n > 1) {
                int idx = 0;
                for (int i = 0; i < n; i++) {
                    if (strcmp(rot[i], g->map_name) == 0) { idx = i; break; }
                }
                next_map_hint = rot[(idx + 1) % n];
            }
        }
        if (g->matches_on_map + 1 >= OAS_MATCHES_PER_MAP && strcmp(next_map_hint, g->map_name) != 0) {
            snprintf(hint, sizeof(hint), "Next map: %s  ·  auto-starts in %d",
                     next_map_hint, (int)remaining + 1);
        } else {
            snprintf(hint, sizeof(hint), "Next round in %d", (int)remaining + 1);
        }
        int hw2 = MeasureText(hint, 18);
        DrawText(hint, sw/2 - hw2/2, py + 260, 18,
                 (Color){200, 200, 220, (unsigned char)(200 * a_fade)});

        /* Button row */
        int btn_y = py + 290;
        unsigned char ba = (unsigned char)(220 * a_fade);
        const char* play_lbl = "[ENTER]  Play Again";
        const char* menu_lbl = "[ESC]  Main Menu";
        int pw = MeasureText(play_lbl, 18), mw2 = MeasureText(menu_lbl, 18);
        DrawText(play_lbl, sw/2 - pw - 30, btn_y, 18, (Color){100, 230, 100, ba});
        DrawText(menu_lbl, sw/2 + 30,      btn_y, 18, (Color){220, 180, 100, ba});
        (void)mw2;
    }
    /* Script HUD overlay — scripts may draw custom widgets on top */
    script_on_hud_draw((Game*)g, sw, sh, g->local_player_slot);

    /* Flush any pending event screenshot — called last so HUD is in the image */
    {
        char ss_path[256];
        if (log_screenshot_consume(ss_path, sizeof(ss_path))) {
            TakeScreenshot(ss_path);
            LOG_I("[capture] %s", ss_path);
        }
    }
}

/* Full scoreboard overlay — shown while the local player holds TAB in-game. */
void render_scoreboard(const Game* g) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    int panel_w = 700;
    int panel_h = 60 + OAS_MAX_PLAYERS * 26;
    int px = sw/2 - panel_w/2;
    int py = sh/2 - panel_h/2;
    DrawRectangle(px - 8, py - 8, panel_w + 16, panel_h + 16, (Color){0, 0, 0, 180});
    DrawRectangleLines(px - 8, py - 8, panel_w + 16, panel_h + 16,
                       (Color){255, 220, 80, 255});

    const char* mode_label = "ARENA";
    if      (g->mode == OAS_MODE_TDM) mode_label = "TEAM DEATHMATCH";
    else if (g->mode == OAS_MODE_CTF) mode_label = "CAPTURE THE FLAG";
    else if (g->mode == OAS_MODE_SANDBOX) mode_label = "SANDBOX";

    char title[128];
    if (g->time_limit > 0.0f) {
        float rem = g->time_limit - g->round_time;
        if (rem < 0) rem = 0;
        int mins = (int)(rem / 60.0f), secs = (int)rem % 60;
        snprintf(title, sizeof(title), "%s · Frag %d · %d:%02d",
                 mode_label, g->frag_limit, mins, secs);
    } else {
        snprintf(title, sizeof(title), "%s · Frag %d", mode_label, g->frag_limit);
    }
    DrawText(title, px + 16, py + 10, 20, (Color){255, 220, 80, 255});

    /* Column headers */
    int col_name = px + 16;
    int col_team = px + 260;
    int col_score = px + 380;
    int col_deaths = px + 480;
    int col_kd = px + 580;
    int hy = py + 40;
    DrawText("Name",   col_name,   hy, 16, (Color){180, 180, 200, 255});
    DrawText("Team",   col_team,   hy, 16, (Color){180, 180, 200, 255});
    DrawText("Score",  col_score,  hy, 16, (Color){180, 180, 200, 255});
    DrawText("Deaths", col_deaths, hy, 16, (Color){180, 180, 200, 255});
    DrawText("K/D",    col_kd,     hy, 16, (Color){180, 180, 200, 255});
    DrawLine(px + 8, hy + 20, px + panel_w - 8, hy + 20,
             (Color){120, 120, 140, 160});

    /* Sort slots by score descending */
    int order[OAS_MAX_PLAYERS];
    int n = 0;
    for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
        if (g->player_connected[i]) order[n++] = i;
    }
    /* Simple insertion sort (n is tiny) */
    for (int i = 1; i < n; i++) {
        int k = order[i], j = i - 1;
        while (j >= 0 && g->score[order[j]] < g->score[k]) {
            order[j+1] = order[j]; j--;
        }
        order[j+1] = k;
    }

    int row_y = hy + 28;
    for (int i = 0; i < n; i++) {
        int slot = order[i];
        Color tcol = WHITE;
        if (g->player_teams[slot] == 1) tcol = (Color){255, 140, 130, 255};
        else if (g->player_teams[slot] == 2) tcol = (Color){130, 190, 255, 255};
        if (slot == g->local_player_slot) tcol = (Color){255, 220, 80, 255};

        DrawText(g->player_names[slot], col_name, row_y, 16, tcol);

        const char* team_s = "—";
        if (g->player_teams[slot] == 1) team_s = "RED";
        else if (g->player_teams[slot] == 2) team_s = "BLUE";
        DrawText(team_s, col_team, row_y, 16, tcol);

        DrawText(TextFormat("%d", g->score[slot]),  col_score,  row_y, 16, tcol);
        DrawText(TextFormat("%d", g->deaths[slot]), col_deaths, row_y, 16, tcol);
        if (g->deaths[slot] > 0) {
            DrawText(TextFormat("%.2f", (float)g->score[slot] / (float)g->deaths[slot]),
                     col_kd, row_y, 16, tcol);
        } else {
            DrawText(TextFormat("%d", g->score[slot]), col_kd, row_y, 16, tcol);
        }
        row_y += 26;
    }

    /* Hold-TAB hint at bottom */
    const char* hint = "Hold TAB to view · Released to hide";
    DrawText(hint, px + 16, py + panel_h - 20, 14, (Color){140, 140, 160, 200});
}

/* F3 debug overlay — top-left live view of engine state, plus ring-buffer
 * log tail at the bottom. */
void render_debug_overlay(const Game* g, float mouse_dx, float mouse_dy) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    int x = 10, y = 10;
    int panel_w = 440;
    int panel_h = 440;
    DrawRectangle(x, y, panel_w, panel_h, (Color){0, 0, 0, 180});
    DrawRectangleLines(x, y, panel_w, panel_h, (Color){80, 255, 120, 200});

    int line_y = y + 8;
    int line_h = 16;
    #define DBG_LINE(...) do { \
        DrawText(TextFormat(__VA_ARGS__), x + 8, line_y, 14, \
                 (Color){200, 255, 220, 255}); \
        line_y += line_h; \
    } while(0)

    DBG_LINE("OAS v%s — DEBUG (F3 to close)", OAS_VERSION);
    DBG_LINE("FPS: %d | Frame: %.2f ms | Tick: %u",
             GetFPS(), GetFrameTime() * 1000.0f, g->tick);
    DBG_LINE("Screen: %dx%d  DPI: %.2f",
             sw, sh, GetWindowScaleDPI().x);

    /* Entity counts */
    int n_players = 0, n_pickups = 0, n_proj = 0, n_fx = 0, n_flags = 0;
    for (int i = 0; i < g->ent_count; i++) {
        const OasEntity* e = &g->ents[i];
        if (!e->active) continue;
        switch (e->type) {
            case ENT_PLAYER:     n_players++; break;
            case ENT_PICKUP:     n_pickups++; break;
            case ENT_PROJECTILE: n_proj++; break;
            case ENT_EFFECT:     n_fx++; break;
            case ENT_FLAG:       n_flags++; break;
            default: break;
        }
    }
    DBG_LINE("Ents: players=%d pickups=%d proj=%d fx=%d flags=%d",
             n_players, n_pickups, n_proj, n_fx, n_flags);
    DBG_LINE("Host: %s  LocalSlot: %d  Mode: %d",
             g->is_host ? "YES" : "NO", g->local_player_slot, g->mode);

    /* Local player state */
    if (g->local_player_slot >= 0 && g->local_player_slot < OAS_MAX_PLAYERS) {
        const OasEntity* me = (const OasEntity*)game_player_entity((Game*)g,
                                 g->local_player_slot);
        if (me) {
            DBG_LINE(" -- Local Player --");
            DBG_LINE("Pos: %.2f %.2f %.2f",  me->pos.x, me->pos.y, me->pos.z);
            DBG_LINE("Vel: %.2f %.2f %.2f (|v|=%.2f)",
                     me->vel.x, me->vel.y, me->vel.z,
                     sqrtf(me->vel.x*me->vel.x + me->vel.y*me->vel.y +
                           me->vel.z*me->vel.z));
            DBG_LINE("Yaw: %.3f rad (%.1fdeg) Pitch: %.3f (%.1fdeg)",
                     me->yaw, me->yaw * 57.29578f,
                     me->pitch, me->pitch * 57.29578f);
            DBG_LINE("HP: %d  Armor: %d  Weapon: %d  Flags: 0x%04X",
                     me->health, me->armor, me->weapon, me->flags);
            DBG_LINE("Ammo: pistol=%d shells=%d rockets=%d rails=%d mg=%d",
                     me->ammo[0], me->ammo[1], me->ammo[2], me->ammo[3], me->ammo[4]);
            DBG_LINE("OnGround: %s  Spawn protect: %.2f",
                     (me->flags & EF_ON_GROUND) ? "Y" : "N",
                     me->spawn_protect);
        }
    }

    DBG_LINE("Mouse dx/dy: %+.2f %+.2f", mouse_dx, mouse_dy);
    DBG_LINE("Round time: %.1f / %.0f  | ended: %s",
             g->round_time, g->time_limit,
             g->match_ended ? "YES" : "no");

    /* Log tail */
    line_y += 6;
    DrawText("--- Log ---", x + 8, line_y, 12, (Color){180, 220, 255, 255});
    line_y += 14;
    int count = log_ring_count();
    int start = count > 8 ? count - 8 : 0;
    for (int i = start; i < count && line_y < y + panel_h - 4; i++) {
        LogLevel lvl;
        const char* s = log_ring_get(i, &lvl);
        if (!s) continue;
        Color c = (Color){200, 220, 240, 230};
        if (lvl == LL_WARN)  c = (Color){255, 220, 120, 255};
        if (lvl == LL_ERROR) c = (Color){255, 120, 120, 255};
        DrawText(s, x + 8, line_y, 12, c);
        line_y += 13;
    }

    #undef DBG_LINE
}

void render_pause_menu(const Game* g, int selected) {
    (void)g;
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    DrawRectangle(0, 0, sw, sh, (Color){0, 0, 0, 180});
    const char* title = "PAUSED";
    int tw = MeasureText(title, 48);
    DrawText(title, sw/2 - tw/2, 100, 48, (Color){255, 220, 80, 255});

    const char* items[] = { "Resume", "Settings", "Main Menu", "Quit" };
    for (int i = 0; i < 4; i++) {
        int y = 240 + i * 50;
        Color c = (i == selected) ? (Color){255, 220, 80, 255} : WHITE;
        int tx = MeasureText(items[i], 28);
        DrawText(items[i], sw/2 - tx/2, y, 28, c);
    }
    DrawText("W/S select  ·  Enter confirm  ·  Esc resume",
             sw/2 - 180, sh - 60, 16, (Color){180, 180, 200, 200});
}
