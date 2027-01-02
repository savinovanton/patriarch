// Volumetric terrain with the province layer draped over it (E3-T04, ADR-0003 phase P1).
//
// CDLOD: every terrain node is the same (cells x cells) grid instanced with a per-node placement
// (x, y, size, level). Heights come from a texture in the vertex shader; vertices morph towards the
// coarser level near the end of a node's range so there are no pops or cracks between levels.
// World: x = east, y = south (texel units), z = up. Water is a flat plane at z = 0.
//
// Phase P2 lighting: a directional sun, a sky/ground ambient, soft shadows cast by the relief itself (the
// pixel shader marches a ray towards the sun through the height texture, so no shadow map is needed),
// albedo variation, rock on steep slopes, snow on high ground and distance haze.

cbuffer FrameConstants : register(b0) {
    row_major float4x4 view_proj;
    float4 eye_zoom;      // xyz = camera position, w = zoom fraction (0 near .. 1 far)
    float4 map_info;      // x = width, y = height (texels), z = relief (world height of full scale), w = sea level (0..1)
    float4 select_info;   // x = hovered id, y = selected id, z = tint enabled (0/1), w = time
    float4 lod_ranges[4]; // 16 per-level split ranges (float4 packed)
    float4 patch_info;    // x = cells per patch edge, y = maximum canopy height
    float4 sun_dir;       // xyz = unit vector towards the sun
    float4 light_info;    // x = shadow strength, y = shadow steps, z = haze, w = longest shadow (texels)
    float4 sun_color;     // rgb = sunlight colour times intensity (0 at night), w = 1 when the sky is drawn
    float4 ambient_mul;   // rgb = multiplier of the day ambient light
    float4 haze_color;    // rgb = colour of the haze and the horizon
    float4 style_info;    // x = winter palette (0..1), y = colour grading strength, z = vignette, w = painted borders (0/1)
    float4 view_info;     // x, y = target size in pixels, z, w = their reciprocals
    float4 season_info;   // x = autumn tint (0..1), y = capture depth of field strength (0..1), z = cloud height, w = layer fade
    float4 paint_info;    // x = painterly strength (0..1), y, z = wind direction (unit, x east, y south), w = focus distance
    float4 farm_info;     // x = farmland strips strength (0..1)
    float4 water_info;    // x = 1 when the water comes from water_mask (map with a water mask, #801), y = rivers and ice (E5-A10)
    float4 forest_info;   // x = forest strength (E5-A8), y = distance where the trees start to shrink away, z = where they
                          // are gone, w = 1 when the vegetation texture is bound
    float4 motion_info;   // xy = sway coefficients, z = cloud shadow strength, w = cloud drift in texels (E36-T05)
    float4 forest_uv;     // xy = texel position to vegetation uv, z = distance of the simple tree models, w = far forest strength
    float4 road_info;     // x = road strength (E36-T03), y = detail range, z = crossing strength (E36-T09)
    float4 backdrop_info; // x = 1 when background polities are set (E5-A15), y = first palette row of the backdrop
    uint4 precipitation_grid; // x = side, y = stride along x, z = PrecipitationKind, w = day seed
    float weather_strength;
    float3 scenery_anchor;    // shared by forest floor, placement, detail and contact shadows
    float4 ground_info;       // tile side, samples per texel, padded page side, pages per row
    float4 ground_uv;         // xy = reciprocal atlas dimensions, z = town strength, w = locked LOD
    float4 desk_info;         // enabled, plane z, world units per oak repeat, original sky enabled
};

cbuffer MaterialConstants : register(b1) {
    float4 material_colors[16];
};

Texture2D<float> heights : register(t0);
Texture2D<float2> normals : register(t1);
Texture2D<uint> provinces : register(t2);
Texture2D<uint> materials : register(t3);
Texture2D<float4> palette : register(t4);
// Water codes (#801, only bound when water_info.x is set): 0 land, 0.5 lake or inland sea, 1 sea.
Texture2D<float> water_mask : register(t5);
// Vegetation densities (E5-A7/A8, only bound when forest_info.w is set): r = conifer, g = birch, b = bog, a = farmland.
Texture2D<float4> vegetation : register(t6);
Texture2D<float4> forest_canopy : register(t10); // RG = slopes, B = crown height, A = canopy groups
Texture2D<float4> ground_material : register(t15); // RG = slopes, B = soil, A = grass
Texture2D<uint> ground_pages : register(t16);
Texture2D<float4> ground_atlas : register(t17);    // yard, path, paving, verge
Texture2D<float4> desk_oak : register(t18);
Texture2D<float4> woodland : register(t19); // RG = tree heights, BA = coverage, conifer then birch
SamplerState linear_clamp : register(s0);
SamplerState detail_wrap : register(s1);

struct VsIn {
    float2 grid : POSITION;       // per vertex: (0..cells, 0..cells)
    float4 node : TEXCOORD0;      // per instance: x, y, size, level
};

struct VsOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float3 world : TEXCOORD1;
};

float level_range(uint level) {
    return lod_ranges[level >> 2][level & 3];
}

float surface_z(float2 world_xy) {
    const float2 uv = world_xy / map_info.xy;
    const float raw = heights.SampleLevel(linear_clamp, uv, 0);
    return max(raw - map_info.w, 0.0) * map_info.z;  // raw is height / 65535, relief the world height of full scale
}

float3 scenery_eye() {
    return ground_uv.w > 0.5 ? scenery_anchor : eye_zoom.xyz;
}

// At a realm-wide scale a single fine normal can turn a whole pixel into a bright
// snow fleck. Reconstruct the slope over the visible patch with a Sobel stencil.
// A 1-2-1 filter across each edge preserves broad ridges in both map axes.
// All taps are on the ground, independent of the canopy and mesh LOD.
float4 regional_surface(float2 xy, float height, float footprint) {
    // At overview scale a one-pixel stencil still follows individual valley walls.
    // Widen the existing nine taps to a few pixels, preserving the broad ridge axes.
    const float r = footprint * lerp(0.5, 1.25, smoothstep(1.5, 3.8, footprint));
    const float nw = surface_z(xy + float2(-r, -r));
    const float north = surface_z(xy + float2(0.0, -r));
    const float ne = surface_z(xy + float2(r, -r));
    const float west = surface_z(xy + float2(-r, 0.0));
    const float east = surface_z(xy + float2(r, 0.0));
    const float sw = surface_z(xy + float2(-r, r));
    const float south = surface_z(xy + float2(0.0, r));
    const float se = surface_z(xy + float2(r, r));
    const float2 slope = float2((nw - ne) + 2.0 * (west - east) + (sw - se),
                                (nw - sw) + 2.0 * (north - south) + (ne - se));
    // Ease exaggerated vertical lighting as many valleys collapse to one pixel.
    const float rise = 8.0 * r * max(1.0, 0.46 * footprint);
    const float mean = (nw + ne + sw + se + 2.0 * (north + west + east + south) + 4.0 * height) / 16.0;
    return float4(normalize(float3(slope, rise)), mean);
}

// At the scale of a district, the local normal alone loses the shape of the valleys.
// Compare opposite flanks along the projected sunlight, in ground coordinates. Use
// the real elevation field (never the raised canopy), so the same ridge is visible
// through political colours and clearings. Neither picking nor the waterline moves.
float district_relief(float2 xy, float z, float footprint) {
    const float amount = smoothstep(0.16, 0.48, footprint) * (1.0 - smoothstep(1.5, 3.0, footprint));
    [branch] if (amount <= 0.0) {
        return 1.0;
    }
    const float span = 5.0 + 2.0 * min(footprint, 3.0);
    const float2 across = sun_dir.xy * (span / max(length(sun_dir.xy), 0.35));
    const float light_side = surface_z(xy + across);
    const float dark_side = surface_z(xy - across);
    const float slope = (dark_side - light_side) / (2.0 * span);
    const float hollow = (0.5 * (light_side + dark_side) - z) / span;
    const float relief = clamp(0.75 * slope - 0.46 * hollow, -0.16, 0.13);
    return 1.0 + amount * saturate(sun_dir.z * 4.0) * relief;
}

// 1 where the trees are at full height, 0 where the distant crowns fully take over.
float tree_visibility(float d) {
    const float width = max(forest_info.z - forest_info.y, 1.0e-3);
    return smoothstep(0.0, 1.0, (forest_info.z - d) / width);
}

static const float kCanopyUv = 1.0 / 64.0;  // map texels to a repeat of the crown texture

float value_noise(float2 p);

// Break the repeating tile grid without time, screen coordinates or a per-patch seed.
// Both the displaced surface and the forest lighting must follow the same stand.
float2 canopy_uv(float2 xy) {
    const float2 bend = float2(value_noise(xy * 0.036), value_noise(xy * 0.032 + 37.4)) - 0.5;
    return (xy + 9.0 * bend) * kCanopyUv;
}

float canopy_coverage(float2 trees) {
    return smoothstep(0.0, 0.6, trees.x + trees.y);  // the same cover as the forest floor
}

float canopy_land(float z, float slope_sq) {
    // Soften the A8 placement limits at treeline and rock.
    const float relative_height = z / max(map_info.z * (1.0 - map_info.w), 1.0e-3);
    return (1.0 - smoothstep(0.52, 0.64, relative_height)) * (1.0 - smoothstep(0.30, 0.42, slope_sq));
}

float canopy_height(float3 world) {
    const float d = distance(scenery_eye(), world);
    const float fade = 1.0 - tree_visibility(d);
    float height = 0.0;
    [branch] if (fade > 0.0) {
        const float2 trees = vegetation.SampleLevel(linear_clamp, world.xy * forest_uv.xy, 0).rg;
        const float cover = canopy_coverage(trees);
        [branch] if (cover > 0.0) {
            const float2 uv = world.xy / map_info.xy;
            // Lake texels are 0.5 and sea texels 1; lifting only below 0.2 keeps water vertices flat.
            const float inland = water_info.x > 0.5
                                    ? 1.0 - smoothstep(0.0, 0.2, water_mask.SampleLevel(linear_clamp, uv, 0))
                                    : smoothstep(0.0, 0.4, world.z);
            const float2 normal = normals.SampleLevel(linear_clamp, uv, 0);
            const float land = inland * canopy_land(world.z, dot(normal, normal));
            // Independent of the patch level: matching morphed vertices stay matched.
            const float mip = log2(max(1.0, d * (1.0 / 80.0)));
            const float2 relief = forest_canopy.SampleLevel(detail_wrap, canopy_uv(world.xy), mip).ba;
            const float winter_birch = style_info.x * (trees.y / max(trees.x + trees.y, 1.0e-4));
            // Broad groups survive the fine crown mip handoff. Preserve the existing height bound,
            // instance handoff and every water/land/coverage/season mask.
            height = patch_info.y * forest_info.x * forest_uv.w * fade * cover * land *
                     lerp(0.35, 1.0, lerp(relief.x, relief.y, 0.45)) * (1.0 - 0.62 * winter_birch);
        }
    }
    return height;
}

VsOut vs_main(VsIn input) {
    const uint level = (uint)(input.node.w + 0.5);
    const float cell = input.node.z / patch_info.x;

    // Distance used for morphing is measured to the unmorphed vertex.
    const float2 xy0 = input.node.xy + input.grid * cell;
    const float d = distance(eye_zoom.xyz, float3(xy0, surface_z(xy0)));

    // A node of level l is split while the camera is closer than r_l; its parent (range 2 r_l) takes over
    // beyond that, so the node must look like the parent by then. Level 0 has no parent.
    const float r = level_range(level);
    const float k = level == 0 ? 0.0 : saturate((d - 1.5 * r) / (0.5 * r));
    const float2 odd = frac(input.grid * 0.5) * 2.0;  // 1 for odd grid coordinates
    const float2 xy = input.node.xy + (input.grid - odd * k) * cell;

    const float z = surface_z(xy);
    VsOut o;
    o.uv = xy / map_info.xy;
    o.world = float3(xy, z);
    float canopy_z = z;
    [branch] if (forest_uv.w > 0.0) {
        canopy_z += canopy_height(o.world);
    }
    o.pos = mul(view_proj, float4(xy, canopy_z, 1.0));
    return o;
}

// Winter 1703 palette (E5 #269, measured from the winter concept of board 01): fields are warm snow-beige,
// forests dark desaturated conifer, rock and hills muted. Same order as the Material enum; blended with the
// summer colours by style_info.x, so 0 reproduces the summer palette exactly.
static const float3 winter_colors[10] = {
    float3(0.04, 0.12, 0.26),  // DeepWater (water is drawn by water_color)
    float3(0.17, 0.36, 0.50),  // ShallowWater
    float3(0.78, 0.74, 0.66),  // Beach
    float3(0.84, 0.82, 0.77),  // Plains: open snow
    float3(0.80, 0.76, 0.66),  // Steppe: snow with dry grass showing through
    float3(0.17, 0.21, 0.17),  // Forest: dark conifer
    float3(0.68, 0.63, 0.54),  // Hills
    float3(0.44, 0.43, 0.40),  // Rock
    float3(0.90, 0.88, 0.84),  // Snow
    float3(0.72, 0.71, 0.65),  // Tundra
};

// Early October (E5-A4): the summer colours turn golden - meadows ochre, steppe straw, forest amber and
// russet, hills warm. Blended in by season_info.x, so 0 leaves the summer palette untouched.
static const float3 autumn_colors[10] = {
    float3(0.04, 0.12, 0.26),  // DeepWater
    float3(0.17, 0.36, 0.50),  // ShallowWater
    float3(0.80, 0.72, 0.52),  // Beach
    float3(0.66, 0.57, 0.25),  // Plains: stubble and yellowing grass
    float3(0.76, 0.60, 0.28),  // Steppe: straw
    float3(0.34, 0.32, 0.12),  // Forest: amber and russet among the dark conifers
    float3(0.60, 0.44, 0.25),  // Hills
    float3(0.50, 0.47, 0.44),  // Rock
    float3(0.94, 0.95, 0.98),  // Snow
    float3(0.64, 0.58, 0.46),  // Tundra
};

// Colour of a material through the year: the summer palette, tinted towards autumn, blended into the winter one.
float3 season_material(uint m) {
    const float3 summer = lerp(material_colors[m].rgb, autumn_colors[min(m, 9u)], season_info.x);
    return lerp(summer, winter_colors[min(m, 9u)], style_info.x);
}

float3 material_at(int2 texel, int2 size) {
    texel = clamp(texel, int2(0, 0), size - 1);
    const uint m = materials.Load(int3(texel, 0)) & 15;
    // With the forest of the vegetation layer (E5-A8) the forest material is open ground: the forest is painted
    // from the densities instead (forest_ground), so a guessed material does not leave dark forest where the
    // land-cover data has fields.
    if (m == 5 && forest_info.x * forest_info.w > 0.0) {
        return lerp(season_material(m), season_material(3), forest_info.x);
    }
    return season_material(m);
}

float3 palette_color(uint province) {
    return palette.Load(int3(province & 255, province >> 8, 0)).rgb;
}

// Background polities (E5-A15, IMapView::set_backdrop): rows from backdrop_info.y of the palette texture hold
// one texel per province, alpha 0 for a province of the game, alpha k/255 for a province of background polity k
// (rgb its colour). A polity is drawn as one muted area: no province borders inside it, a state border around it.
float4 backdrop_at(uint province) {
    return palette.Load(int3(province & 255, (province >> 8) + (uint)backdrop_info.y, 0));
}

// 0 for a province of the game (and for water or without backdrop), else the background polity's number.
uint backdrop_group(uint province) {
    if (backdrop_info.x < 0.5 || province == 0) {
        return 0;
    }
    return (uint)(backdrop_at(province).a * 255.0 + 0.5);
}

// The area a border is drawn around: the province itself, or the whole background polity it belongs to.
uint border_area(uint province, uint group) {
    return group == 0 ? province : 0x10000u + group;
}

// Colour of the political layer: the palette of the map mode, for a background province its polity's colour
// muted towards grey (the neighbours stay in the background).
float3 political_color(uint province, uint group) {
    if (group == 0) {
        return palette_color(province);
    }
    const float3 c = backdrop_at(province).rgb;
    return lerp(dot(c, float3(0.2126, 0.7152, 0.0722)).xxx, c, 0.55) * 0.9 + 0.08;
}

// Background land in every map mode: desaturated and lifted a little towards the haze, so Russia stands out.
float3 backdrop_fade(float3 albedo, uint group) {
    if (group == 0) {
        return albedo;
    }
    const float luma = dot(albedo, float3(0.2126, 0.7152, 0.0722));
    return lerp(albedo, luma.xxx * 1.08 + 0.03, 0.45);
}

uint province_at(int2 texel, int2 size) {
    texel = clamp(texel, int2(0, 0), size - 1);
    return provinces.Load(int3(texel, 0));
}

float hash21(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float value_noise(float2 p) {
    const float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash21(i), hash21(i + float2(1, 0)), f.x), lerp(hash21(i + float2(0, 1)), hash21(i + float2(1, 1)), f.x), f.y);
}

// The same wind and map coordinates drive the low-frequency light on the ground
// and the visible banks above it. Advect before stretching, so wind speed does
// not depend on direction, camera, update rate or the number of rendered frames.
float2 cloud_uv(float2 xy) {
    const float2 wind = paint_info.yz;
    const float2 p = xy - wind * motion_info.w;
    return float2(dot(p, wind), dot(p, float2(-wind.y, wind.x))) / float2(69.0, 42.0) + float2(13.2, 31.7);
}

float2 cloud_octave(float2 p) {
    return float2(1.71 * p.x + 1.33 * p.y, 1.71 * p.y - 1.33 * p.x) + float2(5.7, 9.2);
}

float cloud_bank(float2 p) {
    return 0.63 * value_noise(p) + 0.37 * value_noise(cloud_octave(p));
}

// Painterly details (E5-A6, docs/dev/map-art-direction.md section 11). The snow of the concept is drawn in long
// wind-swept strokes with swirls, not in a value-noise grain. Two octaves of noise stretched along the wind
// (about 12:1) give the strokes; a slow warp of the coordinates bends them into sweeping curves, and the height
// of the ground is added to the across-wind coordinate, so on slopes the strokes turn along the contour lines
// (iso-lines of v run where the height changes against the wind). Every octave fades out before it would
// alias. Signed, about -0.5..0.5. All sizes are in texels, so the look does not depend on the map. `warp` is
// the slow field (-0.5..0.5) that bends the strokes, also used for the broad colour variations.
float snow_strokes(float2 p, float height, float footprint, out float2 warp) {
    const float2 wind = paint_info.yz;
    warp = float2(value_noise(p * 0.0045), value_noise(p * 0.0045 + 19.7)) - 0.5;
    p += warp * 80.0;  // gentle: a stronger warp folds the field into concentric "knots" like wood grain
    const float u = dot(p, wind);
    const float v = dot(p, float2(-wind.y, wind.x)) + height * 1.2;
    const float o1 = value_noise(float2(u * 0.014, v * 0.15));
    const float o2 = value_noise(float2(u * 0.034, v * 0.38) + 31.4);
    const float f1 = saturate(2.0 - footprint * 0.28);  // 7-texel strokes are gone by about 7 texels per pixel
    const float f2 = saturate(1.6 - footprint * 0.50);  // the finer octave by about 3.2
    return (o1 - 0.5) * 0.72 * f1 + (o2 - 0.5) * 0.28 * f2;
}

// Broad colour variations of a painted landscape: patches of about a province's size a little lighter or
// darker, warmer or cooler. Low frequency, so it holds at any zoom; it reuses the slow warp field of the strokes
// (two noise lookups instead of more). Returns a colour multiplier.
float3 macro_variation(float2 warp) {
    return (1.0 + warp.x * 0.18) * (1.0 + warp.y * float3(0.12, 0.02, -0.12));
}

// Farmland in strips (E5-A9, docs/dev/map-art-direction.md section 12). Until the farmland mask of the map
// (A7) exists, fields lie on the plains material. The land is cut into village cells of kVillageCell texels
// (gently warped); in some of them a clump of fields lies around a point of the cell - blocks of about
// kFieldCell texels in a grid turned by the village and offset row by row like brickwork, with a ragged
// outline. Every block is one field of the three-field rotation - winter rye, spring crop, fallow - ploughed
// in strips of kStripPeriod texels, each household's strip a little different, a dark furrow between them
// and a grass balk around the block. The strips run by a hash of the block on flat ground and along the
// contour lines on slopes. Summer: ripening rye yellow, spring crop green, fallow grey-brown; autumn: stubble
// and the dark ploughland of the winter sowing; winter: snow with only a faint ochre trace of the furrows.
// Sizes are in texels (the real map has about 1 km per texel, so the fields are stylised, sized for the
// screen); the strips fade out before they would alias (full from 4 pixels per strip), the fields by
// kFieldFar texels per pixel.
static const float kVillageCell = 56.0;
static const float2 kFieldCell = float2(9.0, 5.0);  // long and short side of a field block
static const float kStripPeriod = 1.5;
static const float kFieldFar = 1.0;

// 1 where fields are drawn at full strength (up to 0.5 texels per pixel), fading to 0 by kFieldFar.
float farmland_near(float footprint) {
    return saturate((kFieldFar - footprint) * 2.0);
}

uint material_id(int2 texel, int2 size) {
    texel = clamp(texel, int2(0, 0), size - 1);
    return materials.Load(int3(texel, 0)) & 15;
}

// Summer crops and autumn fields of the three-field rotation (rye, spring crop, fallow).
static const float3 kFieldSummer[3] = {float3(0.74, 0.67, 0.40), float3(0.38, 0.50, 0.25), float3(0.58, 0.52, 0.38)};
static const float3 kFieldAutumn[3] = {float3(0.78, 0.69, 0.47), float3(0.70, 0.61, 0.42), float3(0.47, 0.39, 0.29)};

// `color` with the fields painted over it; `amount` = strength x nearness.
float3 farmland(float3 color, float2 texf, int2 size, float footprint, float amount) {
    // Where: the farmland density of the vegetation layer (A7) when the map has one, otherwise the plains,
    // blended over the texel edges like the material colour. Tested first: the same four texels the material
    // blend has just loaded (cached), so forest, hills and steppe leave at once.
    float mask;
    float villages = 0.6;  // share of the village cells with fields around them
    if (farm_info.y > 0.5) {
        mask = smoothstep(0.08, 0.35, vegetation.SampleLevel(linear_clamp, texf * forest_uv.xy, 0).a);
        villages = 0.9;  // the data already says where the fields are
    } else {
        const float2 f = texf - 0.5;
        const int2 b = int2(floor(f));
        const float2 t = frac(f);
        const float4 p = float4(material_id(b, size) == 3, material_id(b + int2(1, 0), size) == 3,
                                material_id(b + int2(0, 1), size) == 3, material_id(b + int2(1, 1), size) == 3);
        mask = smoothstep(0.35, 0.65, lerp(lerp(p.x, p.y, t.x), lerp(p.z, p.w, t.x), t.y));
    }
    if (mask <= 0.0) {
        return color;
    }

    // A slow warp of about 60 texels (two sines each - cheaper than value noise, smooth enough for outlines).
    const float2 warp = 0.5 * sin(texf.yx * float2(0.071, 0.083) + 2.0 * sin(texf * float2(0.043, 0.037)));
    const float2 qv = texf / kVillageCell + warp * 0.35;
    const float2 village = floor(qv);
    const float hv = hash21(village + 0.37);
    if (hv >= villages) {
        return color;  // no village lands here: meadow, waste
    }

    // Field blocks in the frame of the village, around its centre.
    const float2 centre = village + 0.3 + 0.4 * float2(hash21(village + 5.1), hash21(village + 9.7));
    const float turn = hash21(village + 2.9) * 3.14159265;
    const float2 axis = float2(cos(turn), sin(turn));
    const float2 side = float2(-axis.y, axis.x);
    // The grid takes only a trace of the warp: straight-edged blocks, a little hand-drawn.
    const float2 rel = texf + warp * 6.0 - centre * kVillageCell;  // in texels from the centre
    float2 g = float2(dot(rel, axis), dot(rel, side)) / kFieldCell;  // in blocks
    const float row_shift = hash21(float2(floor(g.y), hv * 17.0));
    g.x += row_shift;
    const float2 block = floor(g);
    const float hb = hash21(block + hv * 53.0);
    const float radius = 2.6 + 1.4 * hash21(village + 4.4);  // in short sides: from a hamlet to a large village
    const float2 offset = float2(block.x + 0.5 - row_shift, block.y + 0.5) * kFieldCell / kFieldCell.y;
    if (length(offset) > radius + (hb - 0.5) * 0.5) {
        return color;
    }


    // Direction across the strips (in the block frame): along one side of the block by a hash, turned downhill
    // on slopes, so the strips follow the contours. The slope is taken once at the block centre, so the strips
    // of a block stay straight.
    float2 across = hash21(block + 11.9 + hv) < 0.5 ? float2(1.0, 0.0) : float2(0.0, 1.0);
    const float2 block_rel = offset * kFieldCell.y;  // texels from the village centre, block frame
    const float2 block_tex = centre * kVillageCell + axis * block_rel.x + side * block_rel.y;
    const float2 n_xy = normals.SampleLevel(linear_clamp, block_tex / map_info.xy, 0);
    const float slope = length(n_xy);
    if (slope > 1.0e-4) {
        float2 down = n_xy / slope;
        down = float2(dot(down, axis), dot(down, side));
        across = normalize(lerp(dot(across, down) < 0.0 ? -across : across, down, smoothstep(0.03, 0.12, slope)));
    }

    const float2 local = frac(g);
    const float phase = dot(local * kFieldCell, across) / kStripPeriod;
    const float strip = hash21(float2(floor(phase), hb * 91.7));
    const float detail = saturate(2.0 - 4.0 * footprint / kStripPeriod);  // full from 4 px per strip, none at 2
    const float furrow = smoothstep(0.34, 0.5, abs(frac(phase) - 0.5)) * detail;
    const float2 edges = min(local, 1.0 - local) * kFieldCell;
    const float edge = min(edges.x, edges.y);
    const float balk = 1.0 - smoothstep(0.10, 0.35, edge);  // texels of grass around the block

    const uint kind = min((uint)(hb * 3.0), 2u);
    float3 field = lerp(kFieldSummer[kind], kFieldAutumn[kind], season_info.x);
    field *= (1.0 + (strip - 0.5) * 0.16 * detail) * (1.0 - 0.12 * furrow);
    field = lerp(field, color, 0.2);  // a touch of the ground colour keeps the fields in the painting
    const float3 bare = lerp(field, color, balk);
    // Under snow only the ridges of the furrows show through, in the ochre of the concept (#ae9b83).
    const float3 snowy =
        lerp(color, float3(0.68, 0.61, 0.51), (0.06 + 0.32 * furrow * (0.5 + strip)) * (1.0 - balk));
    return lerp(color, lerp(bare, snowy, style_info.x), mask * amount);
}

// Soft shadow of the relief: 1 = lit, 0 = in shadow. The ray starts slightly above the surface and its step
// grows geometrically up to the longest possible shadow; (ray height - terrain height) / distance gives a
// penumbra that widens with distance from the occluder.
float sun_shadow(float3 p) {
    const int steps = (int)(light_info.y + 0.5);
    if (steps <= 0 || light_info.x <= 0.0) {
        return 1.0;
    }
    const float3 sun = sun_dir.xyz;
    const float max_dist = max(light_info.w, 4.0);
    const float growth = pow(max_dist / 1.5, 1.0 / steps);
    float t = 1.5;
    float lit = 1.0;
    [loop] for (int i = 0; i < steps; ++i) {
        const float3 q = p + sun * t;
        if (q.z > map_info.z) {
            break;  // above the highest possible terrain: nothing can shade the point any more
        }
        const float h = surface_z(q.xy);
        lit = min(lit, saturate(6.0 * (q.z - h) / t));
        if (lit < 0.02) {
            break;
        }
        t *= growth;
    }
    return lerp(1.0, lit, light_info.x * (1.0 - 0.4 * style_info.x));  // winter light is softer: shadows are shallower
}

static const float kSummerExposure = 1.75;    // winter is brightened by 2.7, the high summer sun needs much less
static const float kSummerSaturation = 0.90;  // winter keeps 0.72 of the colour

// Colour of the haze and the horizon (before grading); the sky behind the map starts from the same colour.
float3 scene_haze() {
    // Winter haze is a warm grey instead of blue (the concept's horizon), of the same brightness.
    const float haze_luma = dot(haze_color.rgb, float3(0.3333, 0.3333, 0.3333));
    return lerp(haze_color.rgb, haze_luma * float3(1.04, 0.99, 0.90), style_info.x * 0.8);
}

float3 apply_haze(float3 c, float3 world) {
    const float d = distance(eye_zoom.xyz, world);
    float amount = (1.0 - exp(-pow(d / (0.9 * map_info.x), 1.6) * 0.9)) * 0.55 * light_info.z;
    // With the sky (sun_color.w = 1) the edge of the map dissolves into the haze, so the landscape runs into the
    // sky behind it without a visible seam.
    const float2 uv = world.xy / map_info.xy;
    const float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
    amount = max(amount, sun_color.w * (1.0 - smoothstep(0.0, 0.05, edge)));
    return lerp(c, scene_haze(), saturate(amount));
}

// Colour grading and vignette (E5 #269): the low winter sun leaves the lit scene dim, so the picture is
// brightened, passed through a soft shoulder (no clipped snow), toned cool in the shadows and warm in the
// lights and desaturated towards the muted painterly look of the concept; the vignette darkens the edges so
// the UI panels read on top. The grading follows the season (E5-A4): the high summer sun needs a softer
// exposure, keeps more of the colour (green stays green) and a lighter split toning, all eased by the winter
// factor so a changing date never makes the picture jump. Identity when both strengths are 0.
float3 apply_style(float3 c, float2 pixel) {
    const float g = style_info.y;
    if (g > 0.0) {
        const float winter = style_info.x;
        float3 x = c * lerp(1.0, lerp(kSummerExposure * (1.0 + 0.12 * season_info.x), 2.7, winter), g);
        const float l = dot(x, float3(0.2126, 0.7152, 0.0722));
        const float3 tone = lerp(float3(0.94, 0.98, 1.06), float3(1.04, 1.0, 0.94), smoothstep(0.10, 0.65, l));
        x *= lerp(float3(1, 1, 1), tone, g * lerp(0.55, 1.0, winter));
        x = lerp(dot(x, float3(0.2126, 0.7152, 0.0722)).xxx, x, lerp(1.0, lerp(kSummerSaturation, 0.72, winter), g));
        x = x * (1.0 + x / 2.56) / (1.0 + x);  // extended Reinhard shoulder, white point 1.6
        x += 0.05 * (1.0 - x);                 // lifted blacks: dark forest stays a colour, not a hole
        c = lerp(c, x, g);
    }
    if (style_info.z > 0.0) {
        const float2 q = (pixel * view_info.zw - 0.5) * float2(1.8, 2.0);
        c *= 1.0 - style_info.z * smoothstep(0.35, 1.6, dot(q, q));
    }
    return c;
}

float4 finish(float3 c, float3 world, float2 pixel) {
    return float4(saturate(apply_style(apply_haze(c, world), pixel)), 1.0);
}

// Same, then the border layer (rgb + coverage) is laid over the graded picture, so its inks and golds keep
// the exact colours of the design instead of going through exposure and tone mapping.
float4 finish(float3 c, float3 world, float2 pixel, float4 overlay) {
    const float3 graded = saturate(apply_style(apply_haze(c, world), pixel));
    return float4(lerp(graded, overlay.rgb, overlay.a), 1.0);
}

// Sea surface (phase P3a): two scrolling noise layers give a wave normal that flattens with distance (it
// would alias), Fresnel blends the depth colour with the sky, the sun leaves a glint and the shallows near
// the coast carry foam.
float wave_height(float2 p, float time) {
    // Two scrolling layers: long swell and shorter chop (heights in texel units).
    return value_noise(p * 0.045 + float2(time * 0.060, time * 0.035)) * 2.2 +
           value_noise(p * 0.13 + float2(-time * 0.11, time * 0.17)) * 0.9;
}

// `depth` (0 shallow .. 1 deep) picks the colour, `shore` (0..1) the foam.
float3 water_color(float3 world, float depth, float shore) {
    float3 deep = lerp(float3(0.17, 0.36, 0.50), float3(0.04, 0.12, 0.26), sqrt(depth));
    deep = lerp(deep, float3(0.20, 0.25, 0.28) * lerp(1.6, 1.0, sqrt(depth)), style_info.x * 0.75);  // cold steel water

    const float time = select_info.w;
    const float2 p = world.xy;
    const float eps = 1.5;  // texels
    const float ha = wave_height(p, time);
    const float hx = wave_height(p + float2(eps, 0), time);
    const float hy = wave_height(p + float2(0, eps), time);
    // Waves fade out when a pixel covers more than a couple of texels (they would shimmer and alias).
    const float footprint = max(length(ddx(world.xy)), length(ddy(world.xy)));
    const float calm = saturate(1.6 - footprint * 0.5);
    const float2 slope = float2(hx - ha, hy - ha) / eps * calm;
    const float3 n = normalize(float3(-slope, 1.0));

    const float3 v = normalize(eye_zoom.xyz - world);
    const float cos_v = saturate(dot(n, v));
    const float fresnel = clamp(0.02 + 0.98 * pow(1.0 - cos_v, 5.0), 0.0, 0.65);
    const float3 sky = lerp(float3(0.55, 0.66, 0.78), float3(0.30, 0.45, 0.68), saturate(v.z * 1.5)) * ambient_mul.rgb;
    float3 color = lerp(deep, sky, fresnel);

    const float3 h = normalize(sun_dir.xyz + v);
    const float glint = pow(saturate(dot(n, h)), 220.0) * 1.6 * calm;

    const float foam = shore *(0.55 + 0.45 * value_noise(p * 0.9 + time * 0.8));
    color = lerp(color, float3(0.90, 0.95, 0.97), foam * 0.7 * calm);
    // Daylight reaches the water mostly through the sky: follow it down at dusk and at night (the glint below
    // carries the sunlight itself).
    color *= lerp(ambient_mul.rgb, float3(1, 1, 1), 0.2);
    color += sun_color.rgb * glint;
    return color;
}

// Province borders without a staircase (E5-A2). The id texture is a hard mask, so the border is rebuilt as a
// smooth field: the indicator "texel belongs to province P" on a 3x3 grid is interpolated with a quadratic
// B-spline (C1, so a one-texel staircase is rounded off) and the 0.5 iso-line of that field is the border.
// Away from the iso-line the raw field is not a distance (its gradient dies out), so the distance is read off
// the known profile of the spline across a straight edge, f ~ 0.5 + 0.5 tanh(1.7 x) with x in grid cells,
// and converted to screen pixels with the steepest per-pixel change of the texel position along the edge
// normal (this also handles the foreshortening of a tilted view). The sign is positive inside P. The grid
// spacing is a whole number of texels and grows with the texel footprint, so the field is sampled at pixel
// rate far away (no shimmering) and the samples of neighbouring pixels line up (no noise on the line).
static const float kFarFromBorder = 1.0e4;  // pixels; "no border within the support of the field"

float3 border_weights(float d, out float3 deriv) {
    // d in [-0.5, 0.5] is the offset from the nearest grid node; weights of the nodes -1, 0, +1 (xyz).
    deriv = float3(d - 0.5, -2.0 * d, d + 0.5);
    return float3(0.5 * (0.5 - d) * (0.5 - d), 0.75 - d * d, 0.5 * (0.5 + d) * (0.5 + d));
}

float distance_to_edge(float field[9], float3 wx, float3 dwx, float3 wy, float3 dwy, float stride,
                       float2 dtex_dx, float2 dtex_dy) {
    float f = 0.0;
    float2 g = float2(0.0, 0.0);
    [unroll] for (int j = 0; j < 3; ++j) {
        [unroll] for (int i = 0; i < 3; ++i) {
            const float v = field[j * 3 + i];
            f += v * wx[i] * wy[j];
            g += v * float2(dwx[i] * wy[j], wx[i] * dwy[j]);
        }
    }
    const float2 normal = g / max(length(g), 1e-6);
    const float texels_per_pixel = max(length(float2(dot(normal, dtex_dx), dot(normal, dtex_dy))), 1e-3);
    const float x = clamp(2.0 * f - 1.0, -0.97, 0.97);
    return 0.5 * log((1.0 + x) / (1.0 - x)) * (1.0 / 1.7) * stride / texels_per_pixel;
}

// Signed distances in pixels to the edge of the pixel's own province (sea counts as inside) and to the edge
// of the selected province (large negative when nothing is selected), from one set of 3x3 id taps.
void border_distances(float2 texf, int2 size, uint own_id, uint selected, float stride, float2 dtex_dx,
                      float2 dtex_dy, out float own_distance, out float selected_distance, out float state_distance) {
    // With background polities the "own" field is the pixel's area (its province, or its whole background
    // polity), and a third field marks the state the pixel belongs to (0 = the game's own country).
    const uint own_group = backdrop_group(own_id);
    const uint own_area = border_area(own_id, own_group);
    const bool states = backdrop_info.x > 0.5;
    const float2 grid = texf / stride - 0.5;
    const float2 node = floor(grid + 0.5);
    const float2 d = grid - node;
    float3 dwx;
    float3 dwy;
    const float3 wx = border_weights(d.x, dwx);
    const float3 wy = border_weights(d.y, dwy);

    // Most pixels are far from any border. A line through the middle of the support separates at least one of
    // its four corners from the centre, so five taps are enough to see that all agree and the field is
    // constant, which is much cheaper than loading all nine and evaluating the spline.
    float own[9];
    float sel[9];
    float state[9];
    [unroll] for (int k = 0; k < 9; ++k) {
        own[k] = 0.0;
        sel[k] = 0.0;
        state[k] = 0.0;
    }
    float own_sum = 0.0;
    float sel_sum = 0.0;
    float state_sum = 0.0;
    [unroll] for (int t = 0; t < 5; ++t) {
        const int i = t < 4 ? (t & 1) * 2 : 1;
        const int j = t < 4 ? (t >> 1) * 2 : 1;
        const uint id = province_at(int2(floor((node + float2(i - 1, j - 1) + 0.5) * stride)), size);
        const uint group = states ? backdrop_group(id) : 0;
        own[j * 3 + i] = (id == 0 || border_area(id, group) == own_area) ? 1.0 : 0.0;
        sel[j * 3 + i] = (selected != 0 && id == selected) ? 1.0 : 0.0;
        state[j * 3 + i] = (id == 0 || group == own_group) ? 1.0 : 0.0;
        own_sum += own[j * 3 + i];
        sel_sum += sel[j * 3 + i];
        state_sum += state[j * 3 + i];
    }
    if (own_sum > 4.5 && (sel_sum < 0.5 || sel_sum > 4.5)) {
        own_distance = kFarFromBorder;
        selected_distance = sel_sum > 4.5 ? kFarFromBorder : -kFarFromBorder;
        state_distance = kFarFromBorder;
        return;
    }
    [unroll] for (int e = 0; e < 4; ++e) {
        const int i = e < 2 ? e * 2 : 1;
        const int j = e < 2 ? 1 : (e - 2) * 2;
        const uint id = province_at(int2(floor((node + float2(i - 1, j - 1) + 0.5) * stride)), size);
        const uint group = states ? backdrop_group(id) : 0;
        own[j * 3 + i] = (id == 0 || border_area(id, group) == own_area) ? 1.0 : 0.0;
        sel[j * 3 + i] = (selected != 0 && id == selected) ? 1.0 : 0.0;
        state[j * 3 + i] = (id == 0 || group == own_group) ? 1.0 : 0.0;
        state_sum += state[j * 3 + i];
    }
    own_distance = distance_to_edge(own, wx, dwx, wy, dwy, stride, dtex_dx, dtex_dy);
    selected_distance = distance_to_edge(sel, wx, dwx, wy, dwy, stride, dtex_dx, dtex_dy);
    // The state field only changes where two states meet; elsewhere it is constant (no spline needed).
    state_distance = state_sum > 8.5 ? kFarFromBorder : distance_to_edge(state, wx, dwx, wy, dwy, stride, dtex_dx, dtex_dy);
}

// "Over" compositing of a colour with coverage onto a layer (rgb + coverage, not premultiplied).
float4 layer_over(float4 dst, float3 rgb, float coverage) {
    const float a = coverage + dst.a * (1.0 - coverage);
    return float4((rgb * coverage + dst.rgb * dst.a * (1.0 - coverage)) / max(a, 1e-4), a);
}

// The layer over the graded picture. Everything is sized in screen pixels of the 1080p design layout (scaled
// with the target height, so a 4K frame keeps the proportions): a thin ink line (#242e29) in the tone of the
// land, weaker when far away; the selected province gets a light fill (#365847 at 12 %), an inner light line
// (#eee5d2 at 38 %, 1.3 px, about 3 px inside) and a gold contour (#d2b77d, 3 px, soft edge) centred on its
// border, which is why the field of the selected province is used rather than the pixel's own (half of the
// contour lies on the neighbour's side). `inner` is the same distance from a coarser grid, which can see
// far enough inside for the inner line.
// A state border (E5-A15: the game's country against a background polity, or two background polities) is the
// same ink, wider (2 px) and darker, and stays strong when zoomed out.
float4 border_overlay(float own_distance, float selected_distance, float inner_distance, float state_distance,
                      bool has_selection, float scale) {
    float4 layer = float4(0.141, 0.180, 0.161,
                          lerp(0.56, 0.36, eye_zoom.w) * saturate(0.5 * scale + 0.5 - abs(own_distance)));
    if (state_distance < kFarFromBorder) {
        layer = layer_over(layer, float3(0.141, 0.180, 0.161),
                           lerp(0.85, 0.70, eye_zoom.w) * saturate(1.0 * scale + 0.5 - abs(state_distance)));
    }
    if (has_selection) {
        layer = layer_over(layer, float3(0.212, 0.345, 0.278), 0.12 * saturate(selected_distance + 0.5));
        layer = layer_over(layer, float3(0.933, 0.898, 0.824),
                           0.38 * saturate(0.65 * scale + 0.5 - abs(inner_distance - 3.2 * scale)));
        layer = layer_over(layer, float3(0.824, 0.718, 0.490),
                           1.0 - smoothstep(0.9 * scale, 2.1 * scale, abs(selected_distance)));
    }
    return layer;
}

// Bilinear water coverage around `texf` from the water mask (#801): one Gather of the 2x2 texels around the pixel,
// 0.5 on the shore. `lake` is the share of lake water in it (0 = sea).
float mask_cover(float2 texf, out float lake) {
    const float2 f = texf - 0.5;
    const float2 t = frac(f);
    const float4 g = water_mask.GatherRed(linear_clamp, (floor(f) + 1.0) / map_info.xy);
    // Gather order: texels (0, 1), (1, 1), (1, 0), (0, 0) of the 2x2 block.
    const float4 weights = float4((1.0 - t.x) * t.y, t.x * t.y, t.x * (1.0 - t.y), (1.0 - t.x) * (1.0 - t.y));
    const float4 is_water = step(0.25, g);
    const float cover = dot(is_water, weights);
    lake = dot(is_water * step(g, 0.75), weights) / max(cover, 1e-4);
    return cover;
}

// Rivers and ice (E5-A10, docs/dev/map-art-direction.md section 13). Albedos before the light and the grading,
// matched so that the winter style shows the concept's colours: open river water #6e7069 (steel grey, no blue)
// and lake ice #9b9b95 (almost the colour of the snow). Summer water keeps a little green-blue.
static const float3 kRiverWinter = float3(0.30, 0.33, 0.32);
static const float3 kRiverSummer = float3(0.20, 0.32, 0.40);
static const float3 kIce = float3(0.47, 0.51, 0.51);

// Light of a flat open surface (river water, ice), as the terrain gets it with an upward normal.
float3 flat_light(float shadow) {
    const float3 sky_light = lerp(float3(0.40, 0.47, 0.58), float3(0.46, 0.47, 0.50), style_info.x);
    return sky_light * 0.9 * ambient_mul.rgb + sun_color.rgb * (saturate(sun_dir.z) * shadow * 0.95);
}

// Ice under a thin snow: the wind-swept strokes of the snow, a few fine cracks near the camera.
float3 ice_surface(float2 p, float footprint) {
    float2 warp;
    const float s = snow_strokes(p, 0.0, footprint, warp);
    const float near = saturate(1.6 - footprint * 0.5);
    const float crack = 1.0 - smoothstep(0.0, 0.015, abs(value_noise(p * 0.11 + 7.3) - 0.5));
    return kIce * (1.0 + s * 0.22) * (1.0 - 0.07 * crack * near);
}

// Share of a lake pixel that is ice: while the winter factor rises the lakes freeze patch by patch, the shore
// first, and thaw the same way back; in full winter they are frozen over. Seas stay open (the sea look of P3a).
float lake_ice(float2 texf, float lake, float cover) {
    const float winter = style_info.x * water_info.y;
    if (winter <= 0.0 || lake <= 0.0) {
        return 0.0;
    }
    const float patches = value_noise(texf * 0.03);
    return lake * smoothstep(-0.01, 0.01, winter - 0.25 - 0.45 * patches + 0.3 * (1.0 - cover));
}

// Forest (E5-A8, docs/dev/map-art-direction.md section 14). Albedos before the light and the grading, like the
// material colours: dark spruce, lighter and yellower pine, birch light green in summer, gold in autumn and bare
// grey-violet twigs in winter; the forest floor is dark in summer and shaded snow in winter.
static const float3 kSpruceSummer = float3(0.060, 0.115, 0.065);
static const float3 kSpruceWinter = float3(0.080, 0.100, 0.080);
static const float3 kPineSummer = float3(0.115, 0.165, 0.075);
static const float3 kPineWinter = float3(0.105, 0.120, 0.085);
static const float3 kBogPine = float3(0.20, 0.20, 0.10);
static const float3 kBirchSummer = float3(0.26, 0.40, 0.13);
static const float3 kBirchAutumn = float3(0.70, 0.50, 0.11);
static const float3 kBirchWinter = float3(0.36, 0.31, 0.30);
static const float3 kTrunk = float3(0.22, 0.16, 0.11);
static const float3 kPineTrunk = float3(0.42, 0.27, 0.17);
static const float3 kBirchTrunk = float3(0.80, 0.78, 0.72);
static const float3 kTreeSnow = float3(0.86, 0.86, 0.84);
static const float3 kFloorSummer = float3(0.12, 0.16, 0.08);
static const float3 kFloorWinter = float3(0.64, 0.64, 0.63);
static const float3 kBogSummer = float3(0.34, 0.36, 0.22);
static const float3 kBogAutumn = float3(0.46, 0.37, 0.21);
static const float3 kBogWinter = float3(0.78, 0.77, 0.72);

float3 forest_floor() {
    return lerp(kFloorSummer, kFloorWinter, style_info.x);
}

// Crowns of the conifers and of the birches through the year (winter: snow on the conifers, bare birches over snow).
float3 conifer_crown(float pine) {
    const float3 summer = lerp(kSpruceSummer, kPineSummer, pine);
    const float3 winter = lerp(kSpruceWinter, kPineWinter, pine);
    return lerp(summer, winter, style_info.x);
}

float3 birch_crown() {
    return lerp(lerp(kBirchSummer, kBirchAutumn, season_info.x), kBirchWinter, style_info.x);
}

// The ground of the forest: far away the "cap" - the crowns seen from above (snow on the conifers in winter, the
// floor showing through bare birches) - near the camera, where the trees stand as models, the floor between them.
// Bogs are olive-brown in summer and a flat snow field in winter.
float3 forest_ground(float3 color, float2 texf, float3 world, float slope_sq, float2 dx, float2 dy,
                     out float3 crown_light, out float4 stand_color) {
    crown_light = 1.0;
    stand_color = 0.0;
    const float4 v = vegetation.SampleLevel(linear_clamp, texf * forest_uv.xy, 0);
    const float amount = forest_info.x;
    const float3 bog = lerp(lerp(kBogSummer, kBogAutumn, season_info.x), kBogWinter, style_info.x);
    color = lerp(color, bog, saturate(v.b * 1.5) * 0.55 * amount);
    const float trees = saturate(v.r + v.g);
    if (trees <= 0.0) {
        return color;
    }
    const float3 floor_color = forest_floor();
    const float3 conifer = lerp(conifer_crown(0.3), kTreeSnow, 0.22 * style_info.x);
    const float3 birch = lerp(birch_crown(), floor_color, 0.45 * style_info.x);
    const float3 crowns = lerp(birch, conifer, v.r / max(v.r + v.g, 1.0e-4));
    float3 cap = lerp(floor_color, crowns, 0.8);
    const float visible = tree_visibility(distance(scenery_eye(), world));
    const float footprint = max(length(dx), length(dy));
    // Crown groups are sixteen map texels wide. Introduce their shading when small model crowns
    // lose definition in the actual projection (including top-down), rather than waiting solely
    // for the instance range. Remove it again before the groups become undersampled.
    const float groups = smoothstep(0.12, 0.30, footprint) * (1.0 - smoothstep(2.0, 6.0, footprint));
    float group_shade = 1.0;
    [branch] if (forest_uv.w > 0.0 && (visible < 1.0 || groups > 0.0)) {
        const float2 uv = canopy_uv(texf);
        // Slightly widen the footprint for the continuous bend. Computing ddx/ddy after
        // the vegetation branch would produce undefined derivatives on woodland edges.
        const float2 grad_x = dx * (1.10 * kCanopyUv);
        const float2 grad_y = dy * (1.10 * kCanopyUv);
        const float4 relief = forest_canopy.SampleGrad(detail_wrap, uv, grad_x, grad_y);
        const float conifers = v.r / max(v.r + v.g, 1.0e-4);
        const float strength = forest_uv.w * canopy_land(world.z, slope_sq) *
                               lerp(1.0, 0.34, style_info.x * (1.0 - conifers));
        [branch] if (visible < 1.0) {
            // Keep the existing fine crowns, snow, and transition to the close forest floor.
            const float2 crown_normal = relief.rg * 2.0 - 1.0;
            const float diffuse = dot(crown_normal, sun_dir.xy) * saturate(sun_dir.z * 5.0);
            const float shade = 0.78 + 0.72 * relief.b + 0.42 * diffuse;
            const float snow = 0.16 * style_info.x * conifers * smoothstep(0.45, 0.9, relief.b);
            cap = lerp(cap, lerp(cap * shade, kTreeSnow, snow), strength);
        }
        [branch] if (groups > 0.0) {
            // The two fixed world-space offsets cannot swim with the camera. Explicit gradients
            // give all taps the same mip/anisotropic footprint, including while crossing a tile seam.
            const float offset = 2.0 * kCanopyUv;
            const float east = forest_canopy.SampleGrad(detail_wrap, uv + float2(offset, 0.0), grad_x, grad_y).a;
            const float south = forest_canopy.SampleGrad(detail_wrap, uv + float2(0.0, offset), grad_x, grad_y).a;
            const float3 group_normal = normalize(float3((relief.aa - float2(east, south)) * 2.0, 1.0));
            const float diffuse = (dot(group_normal, sun_dir.xyz) - sun_dir.z) * saturate(sun_dir.z * 5.0);
            // Groves carry directional light, not a row of bright circular tops.
            const float shade = clamp(0.85 + 0.26 * relief.a + 0.62 * diffuse, 0.64, 1.21);
            group_shade = lerp(1.0, shade, strength * groups);

            // A political wash replaces most of the ground colour, including the old crown normals.
            // Retain small, sunlit clusters as irradiance over that wash. One fine crown spans four
            // map texels. Retire its edge well before it projects to two pixels, keeping the broad
            // groups above. The filtered world-space fields are shared with the geometry handoff.
            const float resolved = 1.0 - smoothstep(0.70, 1.65, footprint);
            const float patch = smoothstep(0.06, 0.52, relief.a);
            const float crest = smoothstep(0.085, 0.57, relief.b);
            const float rim = dot(relief.rg * 2.0 - 1.0, sun_dir.xy) * saturate(sun_dir.z * 5.0);
            const float crown = clamp(0.83 + 0.30 * crest + 0.56 * rim, 0.60, 1.32);
            const float woods = canopy_coverage(v.rg) * amount * strength * groups;
            const float lit = lerp(1.0, crown, resolved * (0.50 + 0.50 * patch));
            const float3 cool = lerp(float3(0.90, 0.995, 0.91), float3(0.96, 0.985, 1.0), style_info.x);
            const float3 leaves = lerp(cool, float3(1.035, 0.96, 0.86), season_info.x * (1.0 - conifers));
            const float grove = clamp(0.91 + 0.095 * patch + 0.34 * diffuse, 0.77, 1.13);
            crown_light = lerp(1.0, lit * leaves * grove, woods);

            // A regional map pixel covers about a third of a map texel. At this scale the
            // woodland's 18-22 texture-texel silhouettes should be 6-9 pixels tall, not broad
            // translucent hills. Keep the same world anchor as the canopy, and retire these
            // silhouettes before they become subpixel; the existing broad groves remain above.
            const float stands = smoothstep(0.12, 0.28, footprint) * (1.0 - smoothstep(0.55, 1.0, footprint));
            [branch] if (stands > 0.0 && woods > 0.0) {
                const float2 wood_uv = uv;
                const float2 gx = grad_x;
                const float2 gy = grad_y;
                const float2 toward_sun = sun_dir.xy / max(length(sun_dir.xy), 0.30);
                const float2 step_uv = toward_sun * kCanopyUv;
                const float4 tops = woodland.SampleGrad(detail_wrap, wood_uv, gx, gy);
                const float2 face = woodland.SampleGrad(detail_wrap, wood_uv + step_uv * 0.18, gx, gy).rg;
                // A short world-space ray leaves a connected, tapering shadow on the lee side.
                // Every tap uses the same footprint and planted field as its casting crown.
                const float2 near_shadow = woodland.SampleGrad(detail_wrap, wood_uv + step_uv * 1.0, gx, gy).ba;
                const float2 mid_shadow = woodland.SampleGrad(detail_wrap, wood_uv + step_uv * 2.0, gx, gy).ba;
                const float2 far_shadow = woodland.SampleGrad(detail_wrap, wood_uv + step_uv * 3.0, gx, gy).ba;
                const float2 shade_at = max(near_shadow, max(mid_shadow * 0.78, far_shadow * 0.45));
                const float2 mix_species = float2(conifers, 1.0 - conifers);
                const float h = dot(tops.rg, mix_species);
                const float mask = smoothstep(0.12, 0.65, dot(tops.ba, mix_species));
                const float light = saturate(sun_dir.z * 5.0);
                const float sunlit = (h - dot(face, mix_species)) * light;
                const float cast_shadow = dot(shade_at, mix_species) * (1.0 - mask) * light;
                const float density = stands * woods;
                const float self_light = clamp(0.56 + 0.90 * h + 1.65 * sunlit, 0.32, 1.65);
                const float3 tip = lerp(crowns, kTreeSnow, style_info.x * conifers * smoothstep(0.25, 0.8, h));
                const float floor_light = 1.0 - 0.55 * density * cast_shadow;
                // The silhouettes remain solid enough to separate their skirts and leafy lobes
                // from the political wash. Their own lighting is applied after the ground relief.
                stand_color = float4(tip * self_light, 0.94 * density * mask);
                crown_light *= floor_light;
                group_shade *= floor_light;
            }
        }
    }
    const float3 ground = lerp(cap, floor_color, visible) * group_shade;
    return lerp(color, ground, canopy_coverage(v.rg) * amount);
}

float building_joint(float p, float footprint, float width) {
    const float d = abs(frac(p + 0.5) - 0.5);
    const float aa = max(footprint * 0.5, 0.001);
    const float joint = 1.0 - smoothstep(width - aa, width + aa, d);
    return lerp(joint, width * 2.0, smoothstep(0.30, 0.70, footprint));
}

// Staggered courses for both quarried courtyard blocks and brick facades.
float2 masonry(float2 uv, float2 fw, float seed) {
    const float row = floor(uv.y);
    const float shifted_x = uv.x + frac(row * 0.5);
    const float joint = max(building_joint(uv.y, fw.y, 0.045), building_joint(shifted_x, fw.x, 0.035));
    const float variation = (hash21(float2(floor(shifted_x), row) + seed) - 0.5) *
                            (1.0 - smoothstep(0.25, 0.60, max(fw.x, fw.y)));
    return float2(joint, variation);
}

float4 town_ground(float2 xy) {
    const float2 tile = floor(xy / ground_info.x);
    const uint page = ground_pages.Load(int3(tile, 0));
    [branch] if (page == 0u) {
        return 0.0;
    }
    const uint columns = max(1u, (uint)ground_info.w);
    const float2 origin = float2((page - 1u) % columns, (page - 1u) / columns) * ground_info.z;
    // Sample centres are at half-texels. The one-sample gutter continues the adjacent plot.
    const float2 within = (xy - tile * ground_info.x) * ground_info.y + 1.0;
    return ground_atlas.SampleLevel(linear_clamp, (origin + within) * ground_uv.xy, 0);
}

void landscape(float2 xy, float2 dx, float2 dy, float footprint, float strength,
               float winter, inout float3 color, inout float3 normal) {
    // Interleave two scales and orientations to break up repeating clumps. Both stay fixed in map space.
    const float2x2 turn = float2x2(0.8, -0.6, 0.6, 0.8);
    const float4 fine = ground_material.SampleGrad(detail_wrap, xy / 5.3, dx / 5.3, dy / 5.3);
    const float4 coarse = ground_material.SampleGrad(detail_wrap, mul(turn, xy) / 14.7,
                                                      mul(turn, dx) / 14.7, mul(turn, dy) / 14.7);
    const float soil = fine.b - 0.5;
    const float tuft = fine.a - 0.5;
    const float patch = coarse.b - 0.5;
    const float2 slopes = ((fine.rg * 255.0 - 128.0) + mul(coarse.rg * 255.0 - 128.0, turn) * 0.55) / 127.0;
    const float moisture = value_noise(xy * 0.27 + patch * 0.35) + patch * 0.95 + soil * 0.38;
    const float dry = smoothstep(0.45, 0.89, moisture);
    const float lush = 1.0 - smoothstep(0.17, 0.55, moisture);
    const float3 grass = color * (1.0 + dry * float3(0.18, 0.025, -0.10) - lush * float3(0.35, 0.22, 0.18));
    float3 surface = lerp(grass, color, winter);
    float worn = 0.0;
    [branch] if (ground_uv.z > 0.0) {
        // Keep small ruts and the fringe of the yard irregular even inside a single mask sample.
        const float4 plot = town_ground(xy + slopes * 0.045);
        const float variation = (soil * 0.8 + patch * 0.55 + tuft * 0.25);
        const float yard = smoothstep(0.05, 0.95, plot.r + variation * saturate(plot.r * 5.0));
        const float track = smoothstep(0.07, 0.64, plot.g + variation * saturate(plot.g * 6.0));
        const float paved = smoothstep(0.14, 0.80, plot.b + variation * saturate(plot.b * 4.0));
        worn = max(max(yard, track), paved) * ground_uv.z;
        const float3 fringe = lerp(float3(0.47, 0.40, 0.22), float3(0.60, 0.53, 0.33), dry);
        surface = lerp(surface, fringe, plot.a * (1.0 - winter) * ground_uv.z * 0.85);
        float3 earth = lerp(float3(0.30, 0.215, 0.14), float3(0.55, 0.425, 0.28),
                            saturate(0.46 + patch * 2.2 + soil + 0.25 * dry));
        earth = lerp(earth, float3(0.62, 0.49, 0.32), track * 0.85);
        [branch] if (paved > 0.0) {
            const float2 units = float2(4.0, 6.5);
            const float2 blocks = masonry((xy + 0.025 * patch) * units, footprint * units, 17.0);
            const float3 stone = float3(0.54, 0.50, 0.42) * (1.0 + blocks.y * 0.35 - blocks.x * 0.32);
            earth = lerp(earth, stone, paved);
        }
        const float3 packed_snow = lerp(float3(0.74, 0.71, 0.65), float3(0.53, 0.51, 0.47), track);
        earth = lerp(earth, packed_snow, winter * 0.88);
        surface = lerp(surface, earth, worn);
    }
    // The ground normal affects sunlight only, never the macro slope or the actual elevation of a house.
    const float relief = strength * (1.0 - 0.68 * winter);
    const float blades = (1.0 - worn) * (tuft + (coarse.a - 0.5) * 0.36);
    color = lerp(color, surface, strength) * (1.0 + relief * (soil * 0.83 + patch * 0.45 + blades * 1.13));
    normal = normalize(normal - float3(slopes * relief * lerp(1.35, 0.85, worn), 0.0));
}

float4 ps_main(VsOut input) : SV_Target {
    // CDLOD's final root may extend past the raster. Trim only this non-map padding for a desk sheet.
    [branch] if (desk_info.x > 0.5 && (any(input.uv < 0.0) || any(input.uv > 1.0))) {
        discard;
    }
    const int2 size = int2(map_info.xy);
    const float2 texf = input.uv * map_info.xy;
    const int2 texel = clamp(int2(floor(texf)), int2(0, 0), size - 1);
    const float raw = heights.SampleLevel(linear_clamp, input.uv, 0);

    // Where the water is (#801). A map with a water mask takes it from the mask - its land may lie below sea
    // level (the Caspian lowland) and its lakes above it - other maps from "height <= sea level" as before.
    // The mask is blended bilinearly from one Gather of the 2x2 texels around the pixel, so the shore is the
    // 0.5 iso-line of the blend, as smooth as the iso-line of the heights.
    bool water;
    float lake = 0.0;   // share of lake water in the water around the pixel (0 = sea)
    float cover = 1.0;  // bilinear water coverage, 0.5 on the shore
    if (water_info.x > 0.5) {
        cover = mask_cover(texf, lake);
        water = cover >= 0.5;
    } else {
        water = raw <= map_info.w;
    }

    float3 color;
    if (water) {
        const float sea_depth = saturate((map_info.w - raw) / 0.18);
        const float sea_shore = saturate(1.0 - (map_info.w - raw) / 0.02);
        // A lake bed is flat at the mirror (no depth data): a fixed middle depth, foam only along the shore.
        const float lake_shore = saturate((1.0 - cover) * 2.0) * 0.6;
        color = water_color(input.world, lerp(sea_depth, 0.4, lake), lerp(sea_shore, lake_shore, lake));
        const float ice = lake_ice(texf, lake, cover);
        if (ice > 0.0) {
            const float footprint = max(length(ddx(texf)), length(ddy(texf)));
            color = lerp(color, ice_surface(texf, footprint) * flat_light(1.0), ice);
        }
        return finish(color, input.world, input.pos.xy);
    }

    const float2 dtex_dx = ddx(texf);
    const float2 dtex_dy = ddy(texf);
    const float footprint = max(length(dtex_dx), length(dtex_dy));  // texels per pixel

    // Capture depth of field reuses the E5-A6 softening behind the focus: it starts at 1.15x the focus
    // distance and reaches full strength at 2.75x. Painterly filtering limits material shimmer when the
    // pixel footprint spans multiple texels. Both widen the same rotated-grid material taps.
    const float paint = paint_info.x;
    float coc = 0.0;
    [branch] if (season_info.y > 0.0) {
        coc = season_info.y * saturate((distance(eye_zoom.xyz, input.world) / paint_info.w - 1.15) / 1.6);
    }
    const float spread = paint * 0.5 * saturate(footprint - 1.0) + 1.25 * coc;  // radius of the taps in pixels
    const float blur = saturate((footprint - 0.75) * 4.0) * saturate(spread * 8.0);

    // Surface material with bilinear blending so class changes do not show as hard texel edges.
    color = float3(0.0, 0.0, 0.0);
    if (blur < 1.0) {
        const float2 f = texf - 0.5;
        const int2 base = int2(floor(f));
        const float2 t = frac(f);
        const float3 m0 = lerp(material_at(base, size), material_at(base + int2(1, 0), size), t.x);
        const float3 m1 = lerp(material_at(base + int2(0, 1), size), material_at(base + int2(1, 1), size), t.x);
        color = lerp(m0, m1, t.y);
    }
    if (blur > 0.0) {
        static const float2 kTaps[4] = {float2(0.125, 0.375), float2(0.375, -0.125), float2(-0.125, -0.375),
                                        float2(-0.375, 0.125)};
        float3 sum = float3(0.0, 0.0, 0.0);
        [unroll] for (int i = 0; i < 4; ++i) {
            const float2 q = texf + (kTaps[i].x * dtex_dx + kTaps[i].y * dtex_dy) * (2.0 * spread);
            sum += material_at(int2(floor(q)), size);
        }
        color = lerp(color, sum * 0.25, blur);
    }

    // Normal of the relief (also used for the slope).
    const float2 n2 = normals.SampleLevel(linear_clamp, input.uv, 0);
    float3 n = float3(n2, sqrt(saturate(1.0 - dot(n2, n2))));
    const float ground_z = max(raw - map_info.w, 0.0) * map_info.z;
    const float overview = smoothstep(1.0, 3.8, footprint);
    float relief_z = ground_z;
    [branch] if (overview > 0.0) {
        const float4 region = regional_surface(texf, ground_z, footprint);
        n = normalize(lerp(n, region.xyz, overview));
        relief_z = lerp(ground_z, region.w, overview);
    }

    // Farmland strips near the camera (E5-A9); behind the focus they soften away with the rest.
    if (farm_info.x > 0.0 && footprint < kFieldFar) {
        const float amount = farm_info.x * farmland_near(footprint) * (1.0 - coc);
        if (amount > 0.0) {
            color = farmland(color, texf, size, footprint, amount);
        }
    }

    // Forest of the vegetation layer (E5-A8): the floor under the trees near the camera, the cap further away.
    float3 crown_light = 1.0;
    float4 stand_color = 0.0;
    if (forest_info.x > 0.0 && forest_info.w > 0.5) {
        color = forest_ground(color, texf, input.world, dot(n.xy, n.xy), dtex_dx, dtex_dy, crown_light, stand_color);
    }

    // Albedo variation fades out with distance (it would alias), rock on steep slopes, snow on high ground.
    // With the painterly details the strokes below take over most of the value-noise grain.
    const float detail = saturate(1.6 - footprint * 0.45);
    const float noise = lerp(value_noise(texf * 0.35) * 0.6 + value_noise(texf * 1.7) * 0.4, 0.5, overview);
    color *= 1.0 + (noise - 0.5) * (paint > 0.0 ? lerp(0.30, 0.12, paint) : 0.30) * detail;
    const float slope = 1.0 - n.z;
    const float rock = smoothstep(0.16, 0.40, slope + (noise - 0.5) * 0.08);
    color = lerp(color, float3(0.44, 0.40, 0.35) * (0.85 + 0.3 * noise), rock * 0.85);
    const float high = relief_z / max(map_info.z * (1.0 - map_info.w), 0.001);
    const float snow = smoothstep(0.58, 0.78, high + (noise - 0.5) * 0.10) * (1.0 - rock * 0.75);
    color = lerp(color, lerp(float3(0.92, 0.94, 0.97), float3(0.93, 0.91, 0.86), style_info.x), snow);

    if (paint > 0.0) {
        // Snow cover - the open snow of the winter palette (a bright material) and snow on high ground - carries
        // the full strokes: crests a little lighter and warmer, troughs darker and cooler. Bare ground of the other
        // seasons keeps a lighter brush texture, rock its own. Then the broad colour variations.
        const float bright = smoothstep(0.45, 0.70, dot(color, float3(0.2126, 0.7152, 0.0722)));
        const float cover = max(style_info.x * bright, snow);
        float2 warp;
        const float s = snow_strokes(texf, relief_z, footprint, warp);
        // Height-bent strokes can alias on steep snowy walls even when their flat-ground
        // octave is resolved. Keep the low-frequency colour wash, retire the fine strokes.
        const float amp = paint * lerp(0.25, 1.0, cover) * (1.0 - 0.7 * rock) * (1.0 - overview);
        color *= (1.0 + s * 0.32 * amp) * (1.0 + s * cover * amp * float3(0.05, 0.0, -0.07));
        color *= lerp(float3(1.0, 1.0, 1.0), macro_variation(warp), paint);
    }

    const float near_ground = (1.0 - smoothstep(0.095, 0.45, footprint)) * (1.0 - coc) * (1.0 - rock);
    [branch] if (near_ground > 0.0) {
        landscape(texf, dtex_dx, dtex_dy, footprint, near_ground, max(style_info.x, snow), color, n);
    }

    // Political layer: palette colour per province; weaker when close so the landscape shows through.
    const uint prov = provinces.Load(int3(texel, 0));
    const uint hovered = (uint)(select_info.x + 0.5);
    const uint selected = (uint)(select_info.y + 0.5);
    const uint group = backdrop_group(prov);
    color = backdrop_fade(color, group);
    if (select_info.z > 0.5 && prov != 0) {
        const float strength = lerp(0.35, 0.78, eye_zoom.w);
        // Keep ownership hue distinct on both light and dark provinces.
        color = lerp(color, political_color(prov, group) * crown_light, strength);
    }

    // Lighting: warm sun with relief shadows plus a sky/ground ambient.
    const float diffuse = saturate(dot(n, sun_dir.xyz));
    // The full-resolution shadow ray starts at the ground, not at a coarse triangle
    // under a peak. Retire short shadows once the ray steps are smaller than a pixel.
    const float shadow_z = lerp(input.world.z, ground_z, overview);
    const float ray_weight = 1.0 - smoothstep(1.5, 3.0, footprint);
    float shadow = 1.0;
    [branch] if (diffuse > 0.0 && ray_weight > 0.0) {
        shadow = lerp(1.0, sun_shadow(float3(input.world.xy, shadow_z + 0.2)), ray_weight);
    }
    if (coc > 0.0) {
        shadow = lerp(shadow, 1.0, 0.35 * coc);  // behind the focus the relief shading flattens
    }
    [branch] if (motion_info.z > 0.0) {
        // Keep the penumbra broad. Cap its reach at low sun on the exaggerated vertical scale.
        const float reach = clamp((season_info.z - input.world.z) / max(0.25, sun_dir.z), 0.0, 42.0);
        const float2 light_xy = texf + sun_dir.xy * reach;
        const float clouds = smoothstep(0.42, 0.80, cloud_bank(cloud_uv(light_xy)));
        shadow *= 1.0 - 0.30 * motion_info.z * clouds;
    }
    const float3 ground_light = lerp(float3(0.30, 0.28, 0.25), float3(0.38, 0.36, 0.33), style_info.x);  // snow bounce
    const float3 sky_light = lerp(float3(0.40, 0.47, 0.58), float3(0.46, 0.47, 0.50), style_info.x);      // overcast, not blue
    const float3 ambient = lerp(ground_light, sky_light, n.z * 0.5 + 0.5) * 0.9;
    color *= ambient * ambient_mul.rgb + sun_color.rgb * (diffuse * shadow * 0.95);
    color *= district_relief(input.world.xy, relief_z, footprint);
    // Regional crowns already carry their own sun-facing ridge and cast shadow. Lighting
    // them with the ground normal would turn the same silhouettes back into terrain bumps.
    const float3 stand_light = ambient * ambient_mul.rgb + sun_color.rgb * (saturate(sun_dir.z) * shadow * 0.95);
    color = lerp(color, stand_color.rgb * stand_light, stand_color.a * (1.0 - rock));
    if (coc > 0.0) {
        color = lerp(dot(color, float3(0.2126, 0.7152, 0.0722)).xxx, color, 1.0 - 0.2 * coc);  // and colours fade
    }

    // Highlights.
    // (With painted borders the selection is drawn by the border layer below, the hover is a plain lift.)
    const bool painted = style_info.w > 0.5;
    if (prov != 0 && prov == selected && !painted) {
        color = lerp(color, float3(1.0, 0.93, 0.62), 0.32);
    } else if (prov != 0 && prov == hovered && prov != selected) {
        color = lerp(color, float3(1.0, 1.0, 1.0), 0.16);
    }

    if (painted) {
        if (prov == 0) {
            return finish(color, input.world, input.pos.xy);
        }
        const float scale = clamp(view_info.y * (1.0 / 1080.0), 0.75, 4.0);
        const float stride = ceil(max(1.0, footprint));
        const bool has_selection = selected != 0;
        float own_distance;
        float selected_distance;
        float state_distance;
        border_distances(texf, size, prov, selected, stride, dtex_dx, dtex_dy, own_distance, selected_distance,
                         state_distance);
        float inner_distance = selected_distance;
        if (has_selection && prov == selected) {
            // Coarser grid (about 3 px per cell) for the inner line, which lies deeper than the fine one sees.
            float ignored;
            float ignored_state;
            border_distances(texf, size, prov, selected, ceil(max(stride, 3.0 * scale * footprint)), dtex_dx, dtex_dy,
                             ignored, inner_distance, ignored_state);
        }
        return finish(color, input.world, input.pos.xy,
                      border_overlay(own_distance, selected_distance, inner_distance, state_distance, has_selection,
                                     scale));
    }

    // Province borders with constant width in screen pixels: the sample offset follows the texel footprint.
    if (prov != 0) {
        const bool near_selected = prov == selected;
        const float width_px = near_selected ? 1.9 : 1.1;
        const int o = max(1, (int)round(width_px * footprint * 0.5));
        uint ids[4];
        ids[0] = province_at(texel + int2(o, 0), size);
        ids[1] = province_at(texel - int2(o, 0), size);
        ids[2] = province_at(texel + int2(0, o), size);
        ids[3] = province_at(texel - int2(0, o), size);
        bool border = false;
        bool selected_border = false;
        const uint area = border_area(prov, group);
        [unroll] for (int i = 0; i < 4; ++i) {
            const bool other = ids[i] != 0 && border_area(ids[i], backdrop_group(ids[i])) != area;
            border = border || other;
            selected_border = selected_border || (other && (ids[i] == selected || prov == selected));
        }
        if (selected_border) {
            color = float3(1.0, 0.86, 0.30);
        } else if (border) {
            color *= 0.38;
        }
    }
    return finish(color, input.world, input.pos.xy);
}

// River ribbons (E5-A10). The strip of build_river_mesh (two vertices per point) is laid on the terrain here:
// each vertex takes the height under it (the centre's, if the bank is lower), is moved out to the half width -
// but at least about 0.6 px, so a far river stays a thin line that fades (alpha) instead of breaking up - plus
// one pixel of margin for the soft edge, and is lifted towards the eye, because the coarse terrain levels far
// away fill the valleys the rivers run in. The pixel shader draws open water, floes and ice, lit and graded like
// the terrain, and leaves out lakes and the sea (the line runs on through them).
struct RiverIn {
    float2 pos : POSITION;     // centre, texels
    float2 tangent : TANGENT;  // unit, downstream
    float4 info : TEXCOORD0;   // x = half width (texels), y = distance from the source, z = side (-1, +1), w = seed
};

struct RiverOut {
    float4 pos : SV_Position;
    float3 ground : TEXCOORD0;  // the surface point before the lift
    float4 strip : TEXCOORD1;   // x = signed distance from the centre (texels), y = drawn half width, z = true half width,
                                // w = pixels per texel across the river
    float2 flow : TEXCOORD2;    // x = distance from the source (texels), y = seed
};

float2 screen_px(float4 clip) {
    return clip.xy / max(clip.w, 1e-4) * 0.5 * view_info.xy;
}

float3 lift_river_surface(float3 ground) {
    const float3 to_eye = eye_zoom.xyz - ground;
    const float dist = length(to_eye);
    return ground + to_eye / max(dist, 1e-3) * (0.3 + 0.003 * dist);
}

float river_water_cover(float2 xy) {
    float lake;
    return water_info.x > 0.5
               ? mask_cover(xy, lake)
               : saturate((map_info.w - heights.SampleLevel(linear_clamp, xy / map_info.xy, 0)) * 4000.0 + 0.5);
}

float river_ice_band(float winter) {
    return smoothstep(0.05, 0.55, winter) * 0.7;
}

float river_shore_ice(float band, float across, float floes) {
    return smoothstep(-0.04, 0.04, across - (1.0 - band) + (floes - 0.5) * 0.9 * band) * smoothstep(0.0, 0.1, band);
}

RiverOut vs_river(RiverIn v) {
    const float2 n = float2(-v.tangent.y, v.tangent.x);
    const float zc = surface_z(v.pos);
    const float px = max(length(screen_px(mul(view_proj, float4(v.pos + n, zc, 1.0))) -
                                screen_px(mul(view_proj, float4(v.pos, zc, 1.0)))), 1e-4);
    const float drawn = max(v.info.x, 0.6 / px);
    const float offset = v.info.z * (drawn + 1.0 / px);
    const float2 xy = v.pos + n * offset;
    const float3 ground = float3(xy, max(surface_z(xy), zc));
    RiverOut o;
    o.pos = mul(view_proj, float4(lift_river_surface(ground), 1.0));
    o.ground = ground;
    o.strip = float4(offset, drawn, v.info.x, px);
    o.flow = v.info.yw;
    return o;
}

float4 ps_river(RiverOut input) : SV_Target {
    const float px = input.strip.w;
    const float drawn = input.strip.y;
    const float across = input.strip.x / drawn;  // -1 left bank .. 1 right bank (beyond: the soft edge)
    const float u = saturate(abs(across));
    float alpha = saturate((drawn - abs(input.strip.x)) * px + 0.5) * saturate(input.strip.z / drawn) * water_info.y;

    // No ribbon over open water: the lakes on the river's way and the sea at its mouth.
    const float2 texf = input.ground.xy;
    const float bank_detail = smoothstep(3.0, 15.0, px * drawn);
    const float4 grit = ground_material.Sample(detail_wrap, texf / 5.3);
    const float edge = u + (grit.b - 0.5) * 0.25 + (value_noise(texf * 3.0) - 0.5) * 0.11;
    alpha *= 1.0 - bank_detail * smoothstep(0.905, 1.0, edge);
    const float cover = river_water_cover(texf);
    alpha *= 1.0 - smoothstep(0.3, 0.6, cover);
    if (alpha <= 0.002) {
        discard;
    }

    const float footprint = 1.0 / px;  // texels per pixel
    const float near = saturate(1.6 - footprint * 0.5);
    const float winter = style_info.x;
    const float along = input.flow.x;
    const float seed = input.flow.y;

    // Open water: steel grey in winter, a little green-blue in summer, darker over the deep middle and lighter
    // over the shallows; near the camera faint streaks drift downstream.
    float3 water = lerp(kRiverSummer, kRiverWinter, winter) * lerp(0.88, 1.10, u * u);
    const float streak = value_noise(float2(along * 0.30 - select_info.w * 0.5, across * 2.2 + seed * 37.0));
    water *= 1.0 + (streak - 0.5) * 0.14 * near;
    // Inside the existing channel, the shallows give way to a narrow irregular shelf of wet earth.
    const float ripples = value_noise(float2(along * 4.7 - select_info.w * 0.9, across * 14.0 + seed));
    water *= 1.0 + (ripples - 0.5) * 0.13 * bank_detail;
    water = lerp(water, float3(0.26, 0.39, 0.34), bank_detail * smoothstep(0.49, 0.92, edge) * 0.76);
    const float3 bank = lerp(float3(0.30, 0.24, 0.16), float3(0.54, 0.46, 0.29), grit.b);
    water = lerp(water, bank, bank_detail * smoothstep(0.78, 0.91, edge));

    // Ice. While the winter factor rises the floes gather along the banks (a ragged band growing towards the
    // middle), then the river freezes over stretch by stretch; the thaw runs the same way back. A frozen
    // river keeps a faint trace of its channel.
    const float stretch = value_noise(float2(along * 0.012 + seed * 91.0, seed * 13.0));
    const float frozen = smoothstep(-0.04, 0.04, winter - 0.55 - 0.3 * stretch);
    const float floes = value_noise(float2(along * 1.3, across * 2.0 + seed * 53.0));
    const float shore = river_shore_ice(river_ice_band(winter), u, floes);
    const float ice = max(frozen, shore);
    float3 color = water;
    if (ice > 0.0) {
        const float3 ice_color = lerp(ice_surface(texf, footprint), water, 0.18 * (1.0 - u) * frozen);
        color = lerp(water, ice_color, ice);
    }
    color *= flat_light(sun_shadow(float3(input.ground.xy, input.ground.z + 0.2)));
    return float4(finish(color, input.ground, input.pos.xy).rgb, alpha);
}

// Derived routes keep their checked cells, fixed junctions and shallow crossings (E36-T03).
// Share the ribbon projection/terrain lift with rivers; only the narrow earth material differs.
RiverOut vs_road(RiverIn v) {
    return vs_river(v);
}

// Use physical width for coverage even if the vertex path had to pad a ribbon out to
// a screen pixel. Footpaths dissolve before the coach roads, with no discrete LOD switch.
float road_half_width(RiverOut input) {
    return input.strip.z * lerp(0.64, 0.84, saturate(input.flow.y));
}

float road_ribbon_alpha(RiverOut input, float strength) {
    const float px = input.strip.w;
    const float tract = saturate(input.flow.y);
    const float half_width = road_half_width(input);
    const float footprint = max(half_width, 0.5 / px);
    const float coverage = saturate((footprint - abs(input.strip.x)) * px + 0.5) * (half_width / footprint);
    const float scale = px * road_info.y;
    const float visibility = smoothstep(lerp(1.55, 0.70, tract), lerp(4.60, 3.40, tract), scale);
    const float strength_near = lerp(0.60, 0.81, tract);
    const float strength_far = lerp(0.27, 0.44, tract);
    return coverage * strength * visibility * lerp(strength_far, strength_near, smoothstep(3.0, 9.0, scale));
}

bool road_is_land(float2 xy) {
    const int2 cell = clamp(int2(floor(xy)), int2(0, 0), int2(map_info.xy) - 1);
    return water_info.x > 0.5 ? water_mask.Load(int3(cell, 0)) <= 0.1 : heights.Load(int3(cell, 0)) > map_info.w;
}

float road_rut(float across) {
    return 1.0 - smoothstep(0.10, 0.27, abs(abs(across) - 0.48));
}

float4 finish_road(float3 color, RiverOut input, float alpha) {
    color *= flat_light(sun_shadow(float3(input.ground.xy, input.ground.z + 0.2)));
    return float4(finish(color, input.ground, input.pos.xy).rgb, alpha);
}

float4 ps_road(RiverOut input) : SV_Target {
    const float px = input.strip.w;
    const float tract = saturate(input.flow.y);
    const float across = input.strip.x / max(0.5 / px, road_half_width(input));
    const float4 grit = ground_material.Sample(detail_wrap, input.ground.xy / 5.3);
    const float resolved = smoothstep(1.1, 3.8, px * input.strip.z);
    const float verge = smoothstep(0.42, 1.0, abs(across) + (grit.b - 0.5) * 0.42 + (grit.a - 0.5) * 0.24);
    const float alpha = road_ribbon_alpha(input, road_info.x) * (1.0 - resolved * verge);
    if (alpha <= 0.002 || !road_is_land(input.ground.xy)) {
        discard;
    }
    const float winter = saturate(style_info.x);
    const float autumn = saturate(season_info.x);
    const float thaw = 4.0 * winter * (1.0 - winter) * (1.0 - autumn);
    // One foot-worn strip or two wheel tracks. Only resolve the marks when the
    // carriageway spans several pixels, with all wear anchored to the terrain.
    const float rut = lerp(1.0 - smoothstep(0.0, 0.70, abs(across)), road_rut(across), tract) * resolved;
    float3 earth = lerp(float3(0.36, 0.318, 0.235), float3(0.275, 0.23, 0.167), autumn);
    earth = lerp(earth, float3(0.205, 0.187, 0.145), thaw);
    const float3 snow = lerp(float3(0.63, 0.64, 0.61), float3(0.42, 0.44, 0.43), rut);
    float3 color = lerp(earth, snow, smoothstep(0.55, 1.0, winter));
    color *= 1.0 - rut * 0.14 * (1.0 - winter);
    color *= 1.0 + resolved * ((grit.b - 0.5) * 0.64 + (grit.a - 0.5) * (1.0 - rut) * 0.44);
    return finish_road(color, input, alpha);
}

float4 ps_road_crossing(RiverOut input) : SV_Target {
    // The full channel can still be freezing below 0.55 + 0.3 + 0.04 in ps_river.
    const float winter = smoothstep(0.89, 0.98, style_info.x);
    const float bank_distance = min(input.flow.x, 1.0 - input.flow.x);
    const float ford = 0.85 * smoothstep(0.19, 0.37, bank_distance);
    const float detail = smoothstep(1.0, 4.0, input.strip.w);
    const float rut = road_rut(input.strip.x / max(0.5 / input.strip.w, road_half_width(input)));
    // The short summer mark denotes the shallows; in winter the worn ruts reach both banks.
    const float tracks = smoothstep(0.0, 0.17, bank_distance) * lerp(0.72, 0.24 + 0.76 * rut, detail);
    const float alpha = road_ribbon_alpha(input, road_info.x * road_info.z) * water_info.y *
                        lerp(ford, tracks, winter);
    if (alpha <= 0.002 || !road_is_land(input.ground.xy)) {
        discard;
    }
    const float3 color = lerp(float3(0.39, 0.35, 0.275), float3(0.38, 0.42, 0.44), winter);
    return finish_road(color, input, alpha);
}

// Trees (E5-A8, src/engine/forest.hpp). cs_trees visits a fixed grid of candidate places in each forest tile
// around the camera; a hash of the global candidate cell jitters the place and decides against the vegetation
// densities whether a tree stands there and of which kind, so the forest is the same in every frame. Middling
// densities gather into groves (a slow noise moves the threshold), bogs get a few stunted pines; no trees on
// water, steep slopes or high snow. The models shrink as the canopy takes over. The trees in each
// mesh region carry the relief shadow at their foot, and each region's count drives its indirect draw.
cbuffer ForestConstants : register(b3) {
    float4 frustum_planes[6];  // (n, d): inside when dot(n, p) + d >= 0
    float4 forest_grid;        // x = tile edge, y = candidate places per edge, z = tree height, w = height variation
    float4 forest_lod;         // tile count, detail distance ratio, first detail mesh, LOD variation
    float4 forest_tiles[256];  // xy = tile column and row
    float4 forest_regions[9];  // x = first instance, y = capacity
};

// One instance of a procedural model (trees, E5-A11 buildings), written by a placement pass into the region of its
// mesh and read by the vertex shader of the model.
struct ModelInstance {
    float3 base;    // foot of the model on the surface (world)
    float height;   // trees: world units; buildings: the scale of the model
    float shadow;   // relief shadow at the foot (1 = lit)
    float seed;     // 0..1 per instance
    float p0;       // trees: TreeKind; buildings: rotation about z (radians)
    float p1;       // trees: bog/contact flags; buildings: x scale, negative marks a residential model
};

RWStructuredBuffer<ModelInstance> model_out : register(u0);
RWByteAddressBuffer model_args : register(u1);  // DrawIndexedInstancedIndirect arguments, 5 uints per mesh
StructuredBuffer<ModelInstance> model_instances : register(t7);

// Keep full-precision root coordinates. The remaining fields are bounded, so all species and
// LODs can retain every candidate inside the draw radius in the existing 18 MiB live buffer.
struct TreeInstance {
    float3 base;
    uint attributes;  // 10 height, 10 seed, 6 shadow, 4 contact shadow, 2 species (3 = bog pine)
};
RWStructuredBuffer<TreeInstance> tree_out : register(u0);
StructuredBuffer<TreeInstance> tree_instances : register(t7);

TreeInstance pack_tree(ModelInstance t) {
    TreeInstance tree;
    tree.base = t.base;
    const uint species = t.p1 >= 1.0 ? 3u : (uint)t.p0;
    const uint height = (uint)round(saturate(t.height * 0.5) * 1023.0);
    const uint seed = (uint)(t.seed * 1024.0);
    const uint shadow = (uint)round(saturate(t.shadow) * 63.0);
    const uint contact = (uint)round(frac(t.p1) * 30.0);
    tree.attributes = height | (seed << 10u) | (shadow << 20u) | (contact << 26u) | (species << 30u);
    return tree;
}

ModelInstance unpack_tree(TreeInstance tree) {
    const uint a = tree.attributes;
    const uint species = a >> 30u;
    ModelInstance t;
    t.base = tree.base;
    t.height = (a & 1023u) * (2.0 / 1023.0);
    t.seed = (((a >> 10u) & 1023u) + 0.5) / 1024.0;
    t.shadow = ((a >> 20u) & 63u) / 63.0;
    t.p0 = species == 3u ? 1.0 : (float)species;
    t.p1 = (species == 3u ? 1.0 : 0.0) + ((a >> 26u) & 15u) / 30.0;
    return t;
}

static const uint kTreeLods = 2;
static const uint kArgsStride = 20;  // bytes per draw
static const uint kArgsInstanceCount = 4;

// pcg2d (Jarzynski and Olano 2020): a well mixed hash of the candidate cell, then a PCG step per random number.
uint tree_hash(uint2 p) {
    uint2 v = p * 1664525u + 1013904223u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    return v.x;
}

float next_unit(inout uint state) {
    state = state * 747796405u + 2891336453u;
    uint w = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    w = (w >> 22u) ^ w;
    return (float)(w >> 8) * (1.0 / 16777216.0);
}

// The indirect draws share this order with the contact shadows. Atomic appends used to
// reshuffle equal-depth fragments whenever we left a zoom level and returned to it.
// Each 8x8 group reserves 32 words of paired tags and 9 counts, scanned in place.
// One tag stores a 6-bit rank, a mesh number and a bog flag. No second instance buffer.
RWStructuredBuffer<uint> tree_work : register(u2);
static const uint kNoTree = 15u;
static const uint kTreeMeshes = 9u;
static const uint kTreeGroupWords = 32u + kTreeMeshes;

uint tree_group_edge() {
    return ((uint)forest_grid.y + 7u) / 8u;
}

uint tree_group_base(uint3 group) {
    const uint edge = tree_group_edge();
    return ((group.z * edge + group.y) * edge + group.x) * kTreeGroupWords;
}

struct TreeSite {
    float2 xy;
    float density_pick;
    float species_pick;
    float grow_pick;
    float size_pick;
    float seed;
};

// Keep the exact cell jitter and random sequence in both placement passes.
TreeSite tree_site(uint3 id) {
    const uint slots = (uint)forest_grid.y;
    const uint2 cell = (uint2)forest_tiles[id.z].xy * slots + id.xy;
    uint h = tree_hash(cell);
    const float spacing = forest_grid.x / forest_grid.y;
    const float2 jitter = float2(next_unit(h), next_unit(h));
    TreeSite site;
    site.xy = (float2(cell) + 0.1 + 0.8 * jitter) * spacing;
    site.density_pick = next_unit(h);
    site.species_pick = next_unit(h);
    site.grow_pick = next_unit(h);
    site.size_pick = next_unit(h);
    site.seed = next_unit(h);
    return site;
}

ModelInstance tree_model(TreeSite site, uint kind, float bog, out float d, out float lod, out float close) {
    ModelInstance t;
    t.base = float3(site.xy, surface_z(site.xy));
    d = distance(scenery_eye(), t.base);
    const float grow = saturate(tree_visibility(d) * 1.6 - site.grow_pick * 0.6);
    const float size_scale = lerp(1.0 - forest_grid.w, 1.0 + forest_grid.w, site.size_pick);
    t.height = forest_grid.z * grow * size_scale * (kind == 2u ? 0.9 : 1.0) * (bog > 0.0 ? 0.55 : 1.0);
    t.seed = site.seed;
    t.shadow = 0.0;
    t.p0 = (float)kind;
    lod = forest_uv.z * (1.0 + (2.0 * frac(t.seed * 37.17) - 1.0) * forest_lod.w);
    close = lod * forest_lod.y * t.height / forest_grid.z;
    t.p1 = bog + 0.5 * (1.0 - smoothstep(0.72, 1.0, d / max(close, 1.0e-3)));
    return t;
}

uint classify_tree(uint3 id) {
    const uint slots = (uint)forest_grid.y;
    if (id.x >= slots || id.y >= slots || id.z >= (uint)forest_lod.x) {
        return kNoTree;
    }
    const TreeSite site = tree_site(id);
    const float2 xy = site.xy;
    if (xy.x >= map_info.x || xy.y >= map_info.y) {
        return kNoTree;
    }

    // Which tree, if any: the densities of the cell, the threshold moved by the groves.
    const float4 v = vegetation.SampleLevel(linear_clamp, xy * forest_uv.xy, 0);
    const float p = v.r + v.g + v.b * 0.12;
    if (p <= 0.004) {
        return kNoTree;
    }
    const float clump = value_noise(xy * 0.16) - 0.5;
    const float p_grove = saturate(p + clump * 2.4 * p * (1.0 - saturate(p)));
    const float u = site.density_pick;
    if (u >= p_grove) {
        return kNoTree;
    }
    const float k = u / p_grove * p;  // back into [0, p): the shares of the kinds
    const float pick = site.species_pick;
    uint kind = 2;  // birch
    float bog = 0.0;
    if (k < v.r) {
        kind = pick < 0.68 ? 0u : 1u;  // spruce or pine
    } else if (k >= v.r + v.g) {
        kind = 1;
        bog = 1.0;
    }

    // Not on water, steep slopes or high snow.
    const float2 uv = xy / map_info.xy;
    const float raw = heights.SampleLevel(linear_clamp, uv, 0);
    if (water_info.x > 0.5) {
        float lake;
        if (mask_cover(xy, lake) > 0.2) {
            return kNoTree;
        }
    } else if (raw <= map_info.w + 0.0004) {
        return kNoTree;
    }
    const float2 n2 = normals.SampleLevel(linear_clamp, uv, 0);
    if (dot(n2, n2) > 0.36 || (raw - map_info.w) / max(1.0 - map_info.w, 0.001) > 0.6) {
        return kNoTree;
    }

    float d, lod, close;
    const ModelInstance t = tree_model(site, kind, bog, d, lod, close);
    if (t.height <= 0.0) {
        return kNoTree;
    }
    const bool detailed = d <= close;
    const float3 centre = t.base + float3(0.0, 0.0, 0.5 * t.height);
    // Detailed models also cast a draped contact shadow that can reach past the crown.
    const float radius = (detailed ? 1.5 : 0.65) * t.height;
    [unroll] for (int i = 0; i < 6; ++i) {
        if (dot(frustum_planes[i].xyz, centre) + frustum_planes[i].w < -radius) {
            return kNoTree;
        }
    }

    const uint mesh = detailed ? (uint)forest_lod.z + kind : kind * kTreeLods + (d > lod ? 1u : 0u);
    return mesh | (bog > 0.0 ? 16u : 0u);
}

groupshared uint tree_masks[18];
groupshared uint tree_tags[64];

[numthreads(8, 8, 1)]
void cs_trees(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint lane : SV_GroupIndex) {
    if (lane < 2u * kTreeMeshes) {
        tree_masks[lane] = 0u;
    }
    GroupMemoryBarrierWithGroupSync();
    const uint label = classify_tree(id);
    const uint mesh = label & 15u;
    const uint word = 2u * mesh + (lane >> 5u);
    const uint bit = 1u << (lane & 31u);
    if (mesh != kNoTree) {
        InterlockedOr(tree_masks[word], bit);
    }
    GroupMemoryBarrierWithGroupSync();
    uint rank = 0u;
    if (mesh != kNoTree) {
        rank = countbits(tree_masks[word] & (bit - 1u));
        if (lane >= 32u) {
            rank += countbits(tree_masks[2u * mesh]);
        }
    }
    const uint start = tree_group_base(group);
    if (lane < kTreeMeshes) {
        tree_work[start + 32u + lane] = countbits(tree_masks[2u * lane]) + countbits(tree_masks[2u * lane + 1u]);
    }
    tree_tags[lane] = (label << 6u) | rank;
    GroupMemoryBarrierWithGroupSync();
    if (lane < 32u) {
        tree_work[start + lane] = tree_tags[lane * 2u] | (tree_tags[lane * 2u + 1u] << 16u);
    }
}

groupshared uint tree_sums[256];

// One workgroup per mesh. Scan contiguous blocks in tile, group-y, group-x order.
// At most 256 tiles of 6x6 groups, hence at most 36 counters per lane.
[numthreads(256, 1, 1)]
void cs_tree_prefix(uint3 group : SV_GroupID, uint lane : SV_GroupIndex) {
    const uint mesh = group.x;
    const uint edge = tree_group_edge();
    const uint groups = (uint)forest_lod.x * edge * edge;
    const uint begin = groups * lane / 256u;
    const uint end = groups * (lane + 1u) / 256u;
    uint total = 0u;
    for (uint i = begin; i < end; ++i) {
        total += tree_work[i * kTreeGroupWords + 32u + mesh];
    }
    tree_sums[lane] = total;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint stride = 1u; stride < 256u; stride *= 2u) {
        const uint addend = lane < stride ? 0u : tree_sums[max(lane, stride) - stride];
        GroupMemoryBarrierWithGroupSync();
        tree_sums[lane] += addend;
        GroupMemoryBarrierWithGroupSync();
    }
    uint offset = tree_sums[lane] - total;
    for (uint j = begin; j < end; ++j) {
        const uint address = j * kTreeGroupWords + 32u + mesh;
        const uint count = tree_work[address];
        tree_work[address] = offset;
        offset += count;
    }
    if (lane == 255u) {
        model_args.Store(mesh * kArgsStride + kArgsInstanceCount, min(offset, (uint)forest_regions[mesh].y));
    }
}

// Only surviving cells reconstruct the model and sample the relief shadow.
// The species and LOD are already known, so no vegetation or biome tests are repeated.
[numthreads(8, 8, 1)]
void cs_tree_scatter(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint lane : SV_GroupIndex) {
    const uint start = tree_group_base(group);
    const uint pair = tree_work[start + lane / 2u];
    const uint tag = (pair >> (16u * (lane & 1u))) & 0xFFFFu;
    const uint mesh = (tag >> 6u) & 15u;
    if (mesh == kNoTree) {
        return;
    }
    const uint slot = tree_work[start + 32u + mesh] + (tag & 63u);
    if (slot >= (uint)forest_regions[mesh].y) {
        return;
    }
    const uint detail_mesh = (uint)forest_lod.z;
    const uint kind = mesh >= detail_mesh ? mesh - detail_mesh : mesh / kTreeLods;
    const float bog = (float)((tag >> 10u) & 1u);
    float d, lod, close;
    ModelInstance t = tree_model(tree_site(id), kind, bog, d, lod, close);
    t.shadow = sun_dir.z > 0.0 ? sun_shadow(t.base + float3(0.0, 0.0, 0.2)) : 0.0;
    tree_out[(uint)forest_regions[mesh].x + slot] = pack_tree(t);
}

// Vertex of every procedural model (ModelVertex, src/engine/model_mesh.hpp).
struct ModelVertexIn {
    float3 pos : POSITION;    // model space: trees in units of the tree height, buildings in texels
    float3 normal : NORMAL;
    float2 part : TEXCOORD0;  // x = what the surface is (trees: 0 trunk, 1 crown; buildings: BuildingMaterial), y = self shading
};

struct TreeOut {
    float4 pos : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float3 albedo : TEXCOORD2;
    float4 info : TEXCOORD3;  // x = relief shadow, y = snow on the crown, z = self shading, w = foliage
    float2 grain : TEXCOORD4;
};

TreeOut vs_tree(ModelVertexIn v, uint instance : SV_InstanceID) {
    const ModelInstance t = unpack_tree(tree_instances[instance]);
    const uint kind = (uint)(t.p0 + 0.5);
    // Every tree turned and a little wider or narrower by its seed.
    const float turn = t.seed * 6.2831853;
    const float2 cs = float2(cos(turn), sin(turn));
    const float width = 0.85 + 0.3 * frac(t.seed * 7.31);
    const float2 p = float2(v.pos.x * cs.x - v.pos.y * cs.y, v.pos.x * cs.y + v.pos.y * cs.x) * width;
    const float2 n = float2(v.normal.x * cs.x - v.normal.y * cs.y, v.normal.x * cs.y + v.normal.y * cs.x);
    float3 world = t.base + float3(p, v.pos.z) * t.height;
    [branch] if (any(motion_info.xy != 0.0)) {
        // Use the site seed for the phase and a quadratic bend to keep the root fixed on the ground.
        const float height = max(v.pos.z, 0.0);
        const float sway = dot(cs, motion_info.xy) * height * height * t.height;
        world.xy += paint_info.yz * sway;
    }

    const bool crown = v.part.x > 0.5;
    float3 albedo;
    float snow = 0.0;
    if (kind == 2u) {
        albedo = crown ? birch_crown() : kBirchTrunk;
        snow = 0.25 * style_info.x;  // a little on the bare twigs
    } else {
        const float pine = kind == 1u ? 1.0 : 0.0;
        albedo = crown ? lerp(conifer_crown(pine), kBogPine * lerp(1.0, 0.8, style_info.x), floor(t.p1))
                       : lerp(kTrunk, kPineTrunk, pine);
        snow = 0.7 * style_info.x;
    }
    // Dark inner needles and warmer sunlit tips give the individual whorls depth.
    const float sunlit = saturate(v.pos.z * 0.7 + length(p) * 1.9);
    const float3 tint = lerp(float3(0.74, 0.83, 0.79), float3(1.24, 1.17, 0.95), sunlit);
    albedo *= crown ? lerp(tint, 1.0, style_info.x) : lerp(0.60, 0.92, sunlit);
    albedo *= 0.82 + 0.36 * frac(t.seed * 13.7);
    // Beyond the full mesh, the bright face of a birch and the shadowed needles can fall on
    // adjacent pixels. Ease their contrast toward the seasonal canopy without moving any roots.
    const float far_crown = smoothstep(forest_uv.z, max(forest_info.y, forest_uv.z + 1.0),
                                       distance(scenery_eye(), t.base));
    const float3 grove = lerp(conifer_crown(0.3), birch_crown(), 0.22);
    albedo = lerp(albedo, grove, 0.55 * far_crown);
    // Political tint of the province the tree stands in, as on the ground under it (and the fade of the
    // background polities, E5-A15).
    if (select_info.z > 0.5 || backdrop_info.x > 0.5) {
        const uint prov = provinces.Load(int3(clamp(int2(t.base.xy), int2(0, 0), int2(map_info.xy) - 1), 0));
        const uint group = backdrop_group(prov);
        albedo = backdrop_fade(albedo, group);
        if (prov != 0 && select_info.z > 0.5) {
            albedo = lerp(albedo, political_color(prov, group), lerp(0.35, 0.78, eye_zoom.w));
        }
    }

    TreeOut o;
    o.pos = mul(view_proj, float4(world, 1.0));
    o.world = world;
    o.normal = lerp(float3(n, v.normal.z), float3(0, 0, 1), far_crown * 0.28);
    o.albedo = albedo;
    const float self = v.part.y * lerp(0.50, 1.0, smoothstep(0.0, 0.30, v.pos.z));
    o.info = float4(t.shadow, crown ? snow : 0.0, lerp(self, 0.79, 0.5 * far_crown),
                    crown ? 1.0 - far_crown : 0.0);
    o.grain = float2(v.pos.x - 0.67 * v.pos.y, v.pos.z + 0.68 * v.pos.y) + t.seed;
    return o;
}

float4 ps_tree(TreeOut input) : SV_Target {
    const float3 n = normalize(input.normal);
    const float4 flecks = ground_material.Sample(detail_wrap, input.grain);
    const float grain = (flecks.b - 0.5) * 0.9 + (flecks.a - 0.5) * input.info.w;
    const float3 albedo = lerp(input.albedo * (1.0 + grain), kTreeSnow, input.info.y * smoothstep(0.55, 0.97, n.z));
    // Foliage takes the light softly (wrapped diffuse); the relief shadow at the foot shades the whole tree.
    const float diffuse = saturate(dot(n, sun_dir.xyz) * 0.7 + 0.3) * saturate(sun_dir.z * 8.0);
    const float3 ground_light = lerp(float3(0.30, 0.28, 0.25), float3(0.38, 0.36, 0.33), style_info.x);
    const float3 sky_light = lerp(float3(0.40, 0.47, 0.58), float3(0.46, 0.47, 0.50), style_info.x);
    const float3 ambient = lerp(ground_light, sky_light, n.z * 0.5 + 0.5) * 0.9;
    const float self = input.info.z;
    const float3 color =
        albedo * (ambient * ambient_mul.rgb * self + sun_color.rgb * (diffuse * input.info.x * 0.95 * lerp(0.6, 1.0, self)));
    return finish(color, input.world, input.pos.xy);
}

// Settlements (E5-A11, src/engine/settlements.hpp): the static list of building sites (t8) is culled every frame
// by cs_settlements - against the frustum and by the height of the building on screen - and the survivors are
// appended to the region of their mesh (kind x level of detail); far away, where the buildings of a settlement
// are gone, its marker is drawn at a constant size on screen instead. Mirrors engine::site_look.
cbuffer SettlementConstants : register(b4) {
    float4 town_planes[6];     // (n, d): inside when dot(n, p) + d >= 0
    float4 town_info;          // x = site count, y = pixels of one texel at distance 1, z = strength, w = outskirts strength
    float4 town_lod;           // xy = model fade/LOD pixels, zw = shadow fade/full pixels
    float4 town_house;         // xy = projected roof fade start/width, zw = settlement rank bounds
    float4 town_heights[15];   // x = model height at size 1, yz = close mesh/threshold, w = residential model
    float4 town_marker[5];     // per SettlementRank: x = marker pixels, y = minimum texel px, z = skyline cap
    float4 town_regions[40];   // per mesh: x = first instance, y = capacity
};

struct BuildingSite {
    float2 xy;     // foot of the building (texels)
    float turn;    // rotation about z
    float size;    // scale of the model
    float length;  // extra scale along x; for a marker the height of the settlement's tallest building
    float seed;    // colour seed in 0..1; -1 - seed selects limewashed masonry
    float kind;    // BuildingKind, kBuildingKinds = marker
    float rank;    // SettlementRank
};

StructuredBuffer<BuildingSite> building_sites : register(t8);

static const uint kBuildingKinds = 15;
static const uint kOutskirtsKind = 10;
static const uint kRaisedIzbaKind = 12;
static const uint kMarkerMesh = kBuildingKinds * 2;

// 0 where a building would be lower than town_lod.x pixels, 1 from 1.5 times that.
float town_shown(float px) {
    return saturate((px - town_lod.x) / (0.5 * town_lod.x));
}

// CPU reference is site_look in settlements.cpp. All settlement ranks use the same roof
// fade; their accepted placement and footprint stay fixed. Markers have a separate kind.
bool town_house_model(uint kind, float rank) {
    if (kind >= kBuildingKinds) { return false; }
    return town_heights[kind].w > 0.5 && rank >= town_house.z && rank <= town_house.w;
}

float town_model_shown(float px, uint kind, float rank) {
    if (town_house_model(kind, rank)) {
        const float t = saturate((px - town_house.x) / town_house.y);
        return t * t * (3.0 - 2.0 * t);
    }
    return town_shown(px);
}

[numthreads(64, 1, 1)]
void cs_settlements(uint3 id : SV_DispatchThreadID) {
    if (id.x >= (uint)town_info.x) {
        return;
    }
    const BuildingSite s = building_sites[id.x];
    if ((uint)(s.kind + 0.5) == kOutskirtsKind && town_info.w <= 0.0) { return; }
    const float3 base = float3(s.xy, surface_z(s.xy));
    const float d = max(distance(scenery_eye(), base), 1.0e-3);
    const float texel_px = town_info.y / d;
    const uint kind = (uint)(s.kind + 0.5);
    float scale;
    float height;
    float extent;
    uint mesh;
    if (kind >= kBuildingKinds) {
        const uint rank = min((uint)(s.rank + 0.5), 4u);
        const float px = town_marker[rank].x;
        const float cutoff = town_marker[rank].y;
        const float far_k = cutoff <= 0.0 ? 1.0 : saturate((texel_px - cutoff) / (0.5 * cutoff));
        const float limit = town_marker[rank].z;
        const float skyline = limit > 0.0 ? min(s.length, limit) : s.length;
        const float k = (1.0 - town_shown(skyline * texel_px)) * far_k * town_info.z;
        if (px <= 0.0 || k <= 0.0) {
            return;
        }
        scale = px / texel_px * k;
        height = scale;
        extent = 0.4 * scale;
        mesh = kMarkerMesh;
    } else {
        const bool outskirts = kind == kOutskirtsKind;
        const float px = (outskirts ? 6.0 : town_heights[kind].x) * s.size * texel_px;
        const float shown = town_model_shown(px, kind, s.rank) * town_info.z * (outskirts ? town_info.w : 1.0);
        if (shown <= 0.0) {
            return;
        }
        scale = s.size * shown;
        height = town_heights[kind].x * scale;
        extent = (outskirts ? 5.2 : max(1.0, 0.6 * s.length) * 2.0) * scale;
        const float2 detail = town_heights[kind].yz;
        mesh = detail.x > 0.0 && px >= detail.y ? (uint)detail.x : kind * 2u + (px < town_lod.y ? 1u : 0u);
    }
    const float3 centre = base + float3(0.0, 0.0, 0.5 * height);
    const float radius = 0.5 * height + extent;
    [unroll] for (int i = 0; i < 6; ++i) {
        if (dot(town_planes[i].xyz, centre) + town_planes[i].w < -radius) {
            return;
        }
    }
    const uint first = (uint)town_regions[mesh].x;
    const uint capacity = (uint)town_regions[mesh].y;
    uint slot;
    model_args.InterlockedAdd(mesh * kArgsStride + kArgsInstanceCount, 1u, slot);
    if (slot >= capacity) {
        uint ignored;
        model_args.InterlockedAdd(mesh * kArgsStride + kArgsInstanceCount, 0xFFFFFFFFu, ignored);
        return;
    }
    ModelInstance t;
    t.base = base;
    t.height = scale;
    t.shadow = mesh == kMarkerMesh ? 1.0 : (sun_dir.z > 0.0 ? sun_shadow(base + float3(0.0, 0.0, 0.2)) : 0.0);
    t.seed = s.seed;
    t.p0 = s.turn;
    t.p1 = mesh == kMarkerMesh ? 1.0 : s.length;
    // A private instance flag, not a change to BuildingSite or the placement footprint.
    // vs_building decodes the length before any position/normal calculation.
    if (town_house_model(kind, s.rank)) { t.p1 = -t.p1; }
    model_out[first + slot] = t;
}

// Ground contact uses each existing placement list. Each nearby site emits one terrain-draped quad.
struct GroundShadowOut {
    float4 pos : SV_Position;
    float2 xy : TEXCOORD0;
    float2 local : TEXCOORD1;
    nointerpolation float4 shape : TEXCOORD2;  // xy = footprint radii, zw = short cast offset
    nointerpolation float2 opacity : TEXCOORD3;
};

GroundShadowOut ground_shadow(uint vertex, float2 xy, float2 cs, float2 radius, float2 cast_world,
                              float2 extent, float fade, float sunlight) {
    const float2 corners[6] = {float2(-1, -1), float2(1, -1), float2(-1, 1),
                               float2(-1, 1), float2(1, -1), float2(1, 1)};
    const float2 delta = corners[vertex] * extent;
    const float2 side = float2(-cs.y, cs.x);
    GroundShadowOut o;
    o.xy = xy + delta;
    o.local = float2(dot(delta, cs), dot(delta, side));
    o.shape = float4(radius, dot(cast_world, cs), dot(cast_world, side));
    o.opacity = float2(fade, saturate(sun_dir.z * 6.0) * saturate(light_info.x) * sunlight);
    // A small lift avoids coincident terrain depth without writing depth or hiding other models.
    o.pos = mul(view_proj, float4(o.xy, surface_z(o.xy) + 0.025, 1.0));
    return o;
}

GroundShadowOut vs_tree_shadow(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    const ModelInstance t = unpack_tree(tree_instances[instance]);
    const float2 radius = t.height * (t.p0 > 1.5 ? 0.30 : 0.36);
    const float2 cast_world = -sun_dir.xy * t.height * (0.24 / max(sun_dir.z, 0.48));
    const float2 extent = radius * 1.3 + abs(cast_world);
    return ground_shadow(vertex, t.base.xy, float2(1, 0), radius, cast_world, extent, 2.0 * frac(t.p1), t.shadow);
}

GroundShadowOut vs_building_shadow(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    GroundShadowOut o = (GroundShadowOut)0;
    o.pos = float4(2.0, 2.0, 2.0, 1.0);  // all rejected vertices collapse outside the clip volume
    const BuildingSite s = building_sites[instance];
    const uint kind = (uint)(s.kind + 0.5);
    if (kind >= kBuildingKinds || kind == kOutskirtsKind) { return o; }
    const float h = town_heights[kind].x * s.size;
    // The xy distance is a lower bound: avoid any terrain lookup for distant sites.
    const float limit = h * town_info.y / town_lod.z;
    if (distance(s.xy, scenery_eye().xy) >= limit) { return o; }
    const float3 base = float3(s.xy, surface_z(s.xy));
    const float px = h * town_info.y / max(distance(base, scenery_eye()), 1.0e-3);
    const float shown = town_model_shown(px, kind, s.rank) * town_info.z;
    const float fade = smoothstep(town_lod.z, town_lod.w, px) * shown;
    if (fade <= 0.0) { return o; }
    const float scale = s.size * shown;
    float2 radius = float2(0.68, 0.52);
    if (kind == 1u || kind == 2u || kind == 13u) { radius = float2(1.05, 0.8); }
    if (kind == 3u || kind == 14u) { radius = float2(1.3, 1.05); }
    if (kind == 4u || kind == 7u || kind == 9u) { radius = float2(0.72, 0.72); }
    if (kind == 6u || kind == 8u) { radius = float2(0.55, 0.24); }
    radius *= float2(max(s.length, 0.1), 1.0) * scale;
    const float2 cs = float2(cos(s.turn), sin(s.turn));
    // A broad short offset anchors the mass without pretending to be a long, accurate shadow map.
    const float2 cast_world = -sun_dir.xy * min(h * 0.18 / max(sun_dir.z, 0.3), 1.3 * scale);
    const float2 extent = float2(abs(cs.x) * radius.x + abs(cs.y) * radius.y,
                                 abs(cs.y) * radius.x + abs(cs.x) * radius.y) * 1.3 + abs(cast_world);
    const float bound = length(extent);
    [unroll] for (int i = 0; i < 6; ++i) {
        if (dot(town_planes[i].xyz, base) + town_planes[i].w < -bound) { return o; }
    }
    return ground_shadow(vertex, s.xy, cs, radius, cast_world, extent, fade, 1.0);
}

float4 ps_ground_shadow(GroundShadowOut input) : SV_Target {
    const float2 radius = max(input.shape.xy, float2(0.001, 0.001));
    const float contact = 1.0 - smoothstep(0.12, 1.0, length(input.local / radius));
    const float cast = 1.0 - smoothstep(0.1, 1.0, length((input.local - input.shape.zw) / (radius * 1.3)));
    float alpha = max(contact * 0.32, cast * 0.19 * input.opacity.y) * input.opacity.x;
    // The later river pass retains its usual blend/depth state; lakes and sea receive no ground stamp.
    if (water_info.x > 0.5) {
        alpha *= 1.0 - smoothstep(0.05, 0.3, water_mask.SampleLevel(linear_clamp, input.xy / map_info.xy, 0));
    }
    return float4(0.0, 0.0, 0.0, alpha);
}

// Colours of the BuildingMaterial values: weathered logs and planks, whitewash, the red brick of Moscow, painted
// iron roofs, domes (gold, blue, green or silver by the seed of the building), gilding, sails, the ink of the marker.
static const float3 kLogWall = float3(0.30, 0.22, 0.15);
static const float3 kPlankRoof = float3(0.25, 0.21, 0.18);
static const float3 kWhitewash = float3(0.80, 0.78, 0.72);
static const float3 kBrick = float3(0.50, 0.20, 0.14);
static const float3 kIronRoof = float3(0.20, 0.33, 0.27);
static const float3 kGilding = float3(0.86, 0.63, 0.24);
static const float3 kCanvas = float3(0.62, 0.58, 0.48);
static const float3 kInk = float3(0.07, 0.09, 0.08);

float3 dome_color(float seed) {
    const float k = frac(seed * 4.7);
    if (k < 0.35) {
        return kGilding;
    }
    if (k < 0.6) {
        return float3(0.18, 0.28, 0.50);
    }
    if (k < 0.85) {
        return float3(0.20, 0.40, 0.30);
    }
    return float3(0.55, 0.57, 0.60);
}

// Reuse the terrain's value noise, fading each octave to its mean before it aliases.
// This is the same elongated grain used by the offline close-view material, at map-model scale.
float building_noise(float2 p, float2 footprint) {
    return lerp(value_noise(p), 0.5, smoothstep(0.35, 0.85, max(footprint.x, footprint.y)));
}

struct BuildingOut {
    float4 pos : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float3 albedo : TEXCOORD2;
    float4 info : TEXCOORD3;  // relief shadow, snow, self shading, metal highlight strength
    float3 local_pos : TEXCOORD4;
    float3 object_normal : TEXCOORD5;
    nointerpolation float2 surface : TEXCOORD6;  // material (-1 for transport), instance seed
};

BuildingOut vs_building(ModelVertexIn v, uint instance : SV_InstanceID) {
    const ModelInstance t = model_instances[instance];
    const float2 cs = float2(cos(t.p0), sin(t.p0));
    const bool house_model = t.p1 < 0.0;
    const float length_scale = abs(t.p1);
    const float2 local = float2(v.pos.x * length_scale, v.pos.y);
    const float2 p = float2(local.x * cs.x - local.y * cs.y, local.x * cs.y + local.y * cs.x) * t.height;
    float3 world = t.base + float3(p, v.pos.z * t.height);
    // Only the ground-hugging outskirts drape over the height field. Windows and trim are architectural.
    if (v.part.x >= 9.0 && v.part.x <= 12.0) { world.z = surface_z(world.xy) + v.pos.z * t.height; }
    // Stretching x scales the normal's x by the inverse.
    const float2 nl = float2(v.normal.x / max(length_scale, 1.0e-3), v.normal.y);
    const float3 n = float3(nl.x * cs.x - nl.y * cs.y, nl.x * cs.y + nl.y * cs.x, v.normal.z);

    uint material = (uint)(v.part.x + 0.5);
    float seed = t.seed;
    if (seed < 0.0) {
        seed = -1.0 - seed;
        if (material == 3u) { material = 2u; }
    }
    float3 albedo = kLogWall;
    float snow = 0.0;
    float metal = 0.0;
    switch (material) {
        case 0: albedo = kLogWall * (0.85 + 0.3 * frac(seed * 13.7)); snow = 0.6; break;
        case 1: albedo = lerp(kPlankRoof * float3(0.88, 0.93, 1.02), kPlankRoof * float3(1.17, 1.06, 0.90), frac(seed * 7.3)); snow = 0.95; break;
        case 2: albedo = kWhitewash * lerp(0.94, 1.03, frac(seed * 11.3)); snow = 0.5; break;
        case 3: albedo = kBrick * (0.9 + 0.2 * frac(seed * 5.1)); snow = 0.7; break;
        case 4: albedo = kIronRoof * lerp(float3(0.82, 0.93, 1.06), float3(1.16, 1.07, 0.88), frac(seed * 9.7)); snow = 0.9; metal = 0.18; break;
        case 5: albedo = dome_color(seed); metal = all(albedo == kGilding) ? 1.0 : 0.3; break;
        case 6: albedo = kGilding; metal = 1.0; break;
        case 7: albedo = kCanvas; snow = 0.3; break;
        case 9: albedo = lerp(kFieldSummer[min((uint)(seed * 3.0), 2u)], kFieldAutumn[min((uint)(seed * 3.0), 2u)], season_info.x); snow = 0.97; break;
        case 10: albedo = kFieldSummer[0] * 0.85; snow = 0.9; break;
        case 11: albedo = lerp(float3(0.27, 0.39, 0.19), float3(0.49, 0.37, 0.19), season_info.x); snow = 0.85; break;
        case 12: albedo = kLogWall; snow = 0.8; break;
        case 13: albedo = float3(0.035, 0.049, 0.054); metal = 0.06; break;
        case 14: albedo = float3(0.74, 0.67, 0.53); snow = 0.6; break;
        default: albedo = kInk; break;
    }
    // A readable group of pitched roofs at medium scale. Use
    // projected model-unit size, shared by every vertex of an existing instance.
    // Close architectural textures and all snow/material flags remain unchanged.
    // Frame b0 is already bound in VS. Do not depend on the CS/conditional-shadow b4 binding.
    const float ppu = length(view_proj[1].xyz) * 0.5 * view_info.y;
    const float unit_px = t.height * ppu / max(distance(scenery_eye(), t.base), 1.0e-3);
    const float medium = house_model ? smoothstep(0.55, 1.40, unit_px) * (1.0 - smoothstep(5.0, 12.0, unit_px)) : 0.0;
    if (material == 0u) {
        const float3 wall = float3(0.64, 0.60, 0.51) * lerp(0.96, 1.02, frac(seed * 13.7));
        albedo = lerp(albedo, wall, 0.72 * medium);
    } else if (material == 1u) {
        // At map scale the roof occupies most of the silhouette. Use stable variation in the
        // timber (dark oak through warm shingles) rather than boosting near-black dots.
        const float3 roof = lerp(float3(0.29, 0.182, 0.105), float3(0.56, 0.336, 0.17), frac(seed * 11.7));
        albedo = lerp(albedo, roof, 0.88 * medium);
    } else if (material == 2u) {
        albedo = lerp(albedo, float3(0.76, 0.735, 0.665), 0.25 * medium);
    }
    if (backdrop_info.x > 0.5) {
        const uint prov = provinces.Load(int3(clamp(int2(t.base.xy), int2(0, 0), int2(map_info.xy) - 1), 0));
        albedo = backdrop_fade(albedo, backdrop_group(prov));
    }

    BuildingOut o;
    o.pos = mul(view_proj, float4(world, 1.0));
    o.world = world;
    o.normal = n;
    o.albedo = albedo;
    o.info = float4(t.shadow, snow * style_info.x, v.part.y, metal);
    o.local_pos = float3(local, v.pos.z);
    o.object_normal = float3(nl, v.normal.z);
    o.surface = float2((float)material, seed);
    return o;
}

float4 ps_building(BuildingOut input) : SV_Target {
    float3 n = normalize(input.normal);
    if (dot(n, eye_zoom.xyz - input.world) < 0.0) {
        n = -n;  // thin sails and the inside of the models: light the side that is seen
    }
    float3 base = input.albedo;
    float contact = 1.0;
    float direct_occlusion = 1.0;
    const int material = (int)input.surface.x;
    const float3 p = input.local_pos;
    const float3 footprint = fwidth(p);
    const float3 an = abs(input.object_normal);
    // Box projection keeps courses horizontal on both walls; roofs use their own sloping plane.
    const float2 wall = float2(an.x > an.y ? p.y : p.x, p.z);
    const float2 wall_fw = float2(an.x > an.y ? footprint.y : footprint.x, footprint.z);
    const float2 roof = an.z > 0.85 ? p.xy : float2(an.x > an.y ? p.y : p.x, p.z);
    const float2 roof_fw = an.z > 0.85 ? footprint.xy : wall_fw;
    const float seed = input.surface.y * 19.7;
    if (material == 0) {
        const float2 grain_uv = wall * float2(2.4, 90.0) + seed;
        const float grain = building_noise(grain_uv, wall_fw * float2(2.4, 90.0));
        const float courses = building_joint(wall.y * 9.0, wall_fw.y * 9.0, 0.065);
        const float round_log = cos(wall.y * 9.0 * 6.2831853) *
                                (1.0 - smoothstep(0.25, 0.60, wall_fw.y * 9.0));
        base *= 1.04 + (grain - 0.5) * 0.32 - courses * 0.25 - round_log * 0.065;
    } else if (material == 1 || material == 4) {
        const float boards = material == 1 ? 10.0 : 4.5;
        const float seams = building_joint(roof.x * boards, roof_fw.x * boards, 0.035);
        const float grain = building_noise(roof * float2(55.0, 2.5) + seed, roof_fw * float2(55.0, 2.5));
        const float weather = building_noise(roof * 3.0 + seed, roof_fw * 3.0);
        base *= 1.02 - 0.26 * seams + (weather - 0.5) * 0.16 + (grain - 0.5) * (material == 1 ? 0.28 : 0.07);
    } else if (material == 3) {
        // Half-bond masonry: wide, muted mortar avoids a high-contrast checker at play distance.
        const float2 brick_uv = wall * float2(7.0, 16.0);
        const float2 brick_fw = wall_fw * float2(7.0, 16.0);
        const float2 brick = masonry(brick_uv, brick_fw, seed);
        base = lerp(base * (1.0 + brick.y * 0.25), base * 0.72 + float3(0.10, 0.085, 0.06), brick.x * 0.65);
    } else if (material == 2 || material == 14) {
        const float cloud = building_noise(wall * 3.0 + seed, wall_fw * 3.0);
        const float grit = building_noise(wall * 45.0 + seed, wall_fw * 45.0);
        base *= 1.0 + (cloud - 0.5) * 0.12 + (grit - 0.5) * 0.055;
    }
    if (material == 0 || material == 2 || material == 3 || material == 14) {
        // Ground contact is broad enough to remain visible when the facade is only twenty pixels high.
        contact = lerp(0.68, 1.0, smoothstep(-0.06, 0.28, p.z));
        contact *= lerp(0.76, 1.0, smoothstep(-0.8, 0.15, n.z));
        direct_occlusion = lerp(0.65, 1.0, saturate(input.info.z)) * lerp(0.82, 1.0, contact);
    } else if (material == 13) {
        contact = 0.48;
        direct_occlusion = 0.18;
    }
    const float snow = input.info.y * smoothstep(0.45, 0.9, n.z);
    const float3 albedo = lerp(base, kTreeSnow, snow);
    const float diffuse = saturate(dot(n, sun_dir.xyz)) * saturate(sun_dir.z * 8.0);
    const float3 ground_light = lerp(float3(0.30, 0.28, 0.25), float3(0.38, 0.36, 0.33), style_info.x);
    const float3 sky_light = lerp(float3(0.40, 0.47, 0.58), float3(0.46, 0.47, 0.50), style_info.x);
    const float3 ambient = lerp(ground_light, sky_light, n.z * 0.5 + 0.5) * 0.85;
    const float self = input.info.z;
    float3 color = albedo * (ambient * ambient_mul.rgb * self * contact +
                            sun_color.rgb * (diffuse * input.info.x * direct_occlusion));
    // Metals pick up a broad reflection; snow masks the glint rather than shining like metal.
    const float3 h = normalize(sun_dir.xyz + normalize(eye_zoom.xyz - input.world));
    const float3 reflection = lerp(float3(0.58, 0.67, 0.76), base, saturate(input.info.w));
    color += input.info.w * sun_color.rgb * reflection * 0.6 * pow(saturate(dot(n, h)), 24.0) *
             input.info.x * saturate(sun_dir.z * 8.0) * (1.0 - snow);
    return finish(color, input.world, input.pos.xy);
}

// Seasonal bird flocks (E36-T07). The CPU supplies the world pose and independent wing phase.
struct BirdOut {
    float4 pos : SV_Position;
    float3 world : TEXCOORD0;
    float3 color : TEXCOORD1;
};

BirdOut vs_bird(ModelVertexIn v, float4 pose : TEXCOORD1, float4 flight : TEXCOORD2) {
    float3 local = v.pos;
    float3 n = v.normal;
    if (v.part.x > 0.5) {
        // Mirror the shoulder rotation so both wing tips rise on the upstroke.
        const float side = sign(local.y);
        const float s = side * flight.z;
        const float c = sqrt(saturate(1.0 - s * s));
        const float hinge = side * 0.105;
        const float2 offset = float2(local.y - hinge, local.z - 0.015);
        local.yz = float2(dot(offset, float2(c, -s)) + hinge, dot(offset, float2(s, c)) + 0.015);
        n.yz = float2(dot(n.yz, float2(c, -s)), dot(n.yz, float2(s, c)));
    }
    const float2 forward = flight.xy;
    const float2 across = float2(-forward.y, forward.x);
    const float3 world = pose.xyz + float3(local.x * forward + local.y * across, local.z) * pose.w;
    const float3 normal = float3(n.x * forward + n.y * across, n.z);
    const float3 albedo = flight.w < 0.5 ? float3(0.055, 0.064, 0.078)
                        : flight.w < 1.5 ? float3(0.75, 0.73, 0.66) : float3(0.55, 0.44, 0.31);
    const float diffuse = abs(dot(normal, sun_dir.xyz)) * saturate(sun_dir.z * 8.0);
    BirdOut o;
    o.pos = mul(view_proj, float4(world, 1.0));
    o.world = world;
    o.color = albedo * v.part.y * (0.65 * ambient_mul.rgb + 0.42 * sun_color.rgb * diffuse);
    return o;
}

float4 ps_bird(BirdOut input) : SV_Target {
    return finish(input.color, input.world, input.pos.xy);
}

// E36-T08. The traffic reaches reference A10's smoothed, tessellated path and true strip width.
cbuffer VesselConstants : register(b6) {
    float4 vessel_planes[6];
    float4 vessel_info;        // site count, pixels per texel at distance one, strength
    float4 vessel_regions[3];  // first instance of each mesh
};

struct VesselSite {
    uint first;
    uint last;
    uint kind;
    float seed;
    float lane;
    float phase;
    float speed;
    float min_half_width;
    float2 centre;
    float radius;
    float reserved;
};

struct VesselPoint {
    float2 xy;
    float2 tangent;
    float half_width;
    float along;
    float side;
    float seed;
};

StructuredBuffer<VesselSite> vessel_sites : register(t11);
StructuredBuffer<VesselPoint> vessel_points : register(t12);

float2 vessel_bank_offset(VesselPoint p) {
    return float2(-p.tangent.y, p.tangent.x) * p.half_width;
}

float vessel_edge_distance_sq(float2 xy, float2 a, float2 b) {
    const float2 edge = b - a;
    const float2 to_centre = xy - a;
    const float2 delta = to_centre - edge * saturate(dot(to_centre, edge) / max(dot(edge, edge), 1e-8));
    return dot(delta, delta);
}

// Fit the model's bounding circle inside a local section of the true river strip. Both banks and the
// two cross-sections closing the section count as edges, even if they fold on a very sharp turn.
float vessel_clearance(VesselSite site, uint left, uint right, float2 xy, float along, float max_radius) {
    while (left > site.first && along - vessel_points[left].along < 2.0 * max_radius) {
        --left;
    }
    while (right < site.last && vessel_points[right].along - along < 2.0 * max_radius) {
        ++right;
    }
    VesselPoint a = vessel_points[left];
    float2 na = vessel_bank_offset(a);
    float clearance_sq = vessel_edge_distance_sq(xy, a.xy - na, a.xy + na);
    for (uint j = left + 1; j <= right; ++j) {
        const VesselPoint b = vessel_points[j];
        const float2 nb = vessel_bank_offset(b);
        clearance_sq = min(clearance_sq, vessel_edge_distance_sq(xy, a.xy - na, b.xy - nb));
        clearance_sq = min(clearance_sq, vessel_edge_distance_sq(xy, a.xy + na, b.xy + nb));
        a = b;
        na = nb;
    }
    return sqrt(min(clearance_sq, vessel_edge_distance_sq(xy, a.xy - na, a.xy + na)));
}

[numthreads(64, 1, 1)]
void cs_vessels(uint3 id : SV_DispatchThreadID) {
    if (id.x >= (uint)vessel_info.x) {
        return;
    }
    const VesselSite site = vessel_sites[id.x];
    const float max_scale = site.kind == 2u ? min(site.min_half_width * 0.80, 0.67) : 1.30;
    const float nearest = length(eye_zoom.xy - site.centre) - site.radius;
    if (nearest > max_scale * vessel_info.y) {
        return;
    }

    const float start = vessel_points[site.first].along;
    const float reach_length = vessel_points[site.last].along - start;
    const float u = frac(site.phase + select_info.w * site.speed / reach_length);
    const float along = start + u * reach_length;
    uint left = site.first;
    uint right = site.last;
    while (right - left > 1u) {
        const uint mid = left + (right - left) / 2u;
        if (vessel_points[mid].along <= along) {
            left = mid;
        } else {
            right = mid;
        }
    }
    const VesselPoint a = vessel_points[left];
    const VesselPoint b = vessel_points[right];
    const float t = saturate((along - a.along) / max(b.along - a.along, 1e-6));
    const float2 centre = lerp(a.xy, b.xy, t);
    const float2 na = vessel_bank_offset(a);
    const float2 nb = vessel_bank_offset(b);
    const float2 bank = lerp(na, nb, t);
    const float across = site.lane * 0.5 + 0.5;
    // Same diagonal as append_strip: the lane stays in one of the drawn triangles even at folds.
    const float2 xy = centre + (t + across <= 1.0 ? na * (2.0 * across - 1.0 + t) - nb * t
                                                   : na * (1.0 - t) + nb * (2.0 * across - 2.0 + t));
    const float half_width = lerp(a.half_width, b.half_width, t);
    const float2 heading = lerp(a.tangent, b.tangent, t);
    const float2 direction = normalize(dot(heading, heading) > 1e-6 ? heading : b.xy - a.xy);

    const float ground = surface_z(xy);
    const float3 base = float3(xy, ground);
    [unroll] for (int p = 0; p < 6; ++p) {
        if (dot(vessel_planes[p].xyz, base) + vessel_planes[p].w < -2.0) {
            return;
        }
    }
    const float texel_px = vessel_info.y / max(distance(eye_zoom.xyz, base), 1e-3);
    const float nominal = min(half_width * 0.86, max_scale) * vessel_info.z;
    if (nominal * texel_px <= 1.0 || river_water_cover(xy) > 0.30) {
        return;
    }
    const float clearance = vessel_clearance(site, left, right, xy, along, nominal);
    const float fit = min(nominal, clearance * 0.88);
    // Let the hull clear the reach before its phase wraps back to the start.
    const float end_fade = smoothstep(0.0, 0.07, min(u, 1.0 - u));
    const float scale = fit * smoothstep(1.0, 1.55, fit * texel_px) * end_fade;
    if (scale <= 0.0) {
        return;
    }

    // At this season the channel cannot freeze across. Test the strongest possible shore floe against
    // the hull's circle, including the reduction of bank clearance caused by it.
    const float widest = vessel_points[site.last].half_width;
    const float outer = saturate(1.0 - (clearance - scale) / widest);
    if (river_shore_ice(river_ice_band(style_info.x), outer, 1.0) > 0.0) {
        return;
    }

    // Conservative rectangle for the footprint, with the half width taken from the widest model.
    // Keep the entire footprint off lake/sea transitions where the river ribbon fades out.
    const float2 side = float2(-direction.y, direction.x);
    float water_z = ground;
    [unroll] for (int x = -1; x <= 1; x += 2) {
        [unroll] for (int y = -1; y <= 1; y += 2) {
            const float2 corner = xy + scale * (direction * (0.94 * (float)x) + side * (0.35 * (float)y));
            if (river_water_cover(corner) > 0.30) {
                return;
            }
            water_z = max(water_z, surface_z(corner));
        }
    }
    const float centre_z = surface_z(centre);
    const float left_z = max(surface_z(centre - bank), centre_z);
    const float right_z = max(surface_z(centre + bank), centre_z);

    ModelInstance model;
    model.base = float3(xy, max(lerp(left_z, right_z, across), water_z) + 0.035);
    model.height = scale;
    model.shadow = sun_dir.z > 0.0 ? sun_shadow(model.base + float3(0, 0, 0.2)) : 0.0;
    model.seed = site.seed;
    model.p0 = direction.x;
    model.p1 = direction.y;
    uint slot;
    model_args.InterlockedAdd(site.kind * kArgsStride + kArgsInstanceCount, 1u, slot);
    model_out[(uint)vessel_regions[site.kind].x + slot] = model;
}

BuildingOut vs_vessel(ModelVertexIn v, uint instance : SV_InstanceID) {
    const ModelInstance model = model_instances[instance];
    const float2 direction = float2(model.p0, model.p1);
    const float2 side = float2(-direction.y, direction.x);
    const float3 world = model.base + float3(v.pos.x * direction + v.pos.y * side, v.pos.z) * model.height;
    float3 albedo;
    switch ((uint)v.part.x) {
        case 0: albedo = float3(0.19, 0.095, 0.048); break;  // tarred hull
        case 1: albedo = float3(0.55, 0.35, 0.17); break;    // boards and timber
        case 2: albedo = float3(0.92, 0.81, 0.60); break;    // flax canvas
        case 3: albedo = float3(0.54, 0.25, 0.12); break;    // cargo and barge cabin
        default: albedo = kLogWall; break;
    }
    BuildingOut o = (BuildingOut)0;
    o.pos = mul(view_proj, float4(lift_river_surface(world), 1.0));
    o.world = world;
    o.normal = float3(v.normal.x * direction + v.normal.y * side, v.normal.z);
    o.albedo = albedo * lerp(0.90, 1.10, model.seed);
    o.info = float4(model.shadow, 0.0, v.part.y, 0.0);
    o.surface = float2(-1.0, model.seed);
    return o;
}

// E36-T14. Each site travels along a section of the checked T02 pixel chain and turns back at its ends.
cbuffer RoadTrafficConstants : register(b7) {
    float4 road_traffic_planes[6];
    uint4 road_traffic_offsets;
    uint4 road_traffic_capacity;
    float4 road_traffic_info;  // x = site count, y = pixel scale times detail range, z = strength
};

struct RoadTrafficSite {
    uint first;
    uint last;
    uint kind;
    float seed;
    float phase;
    float speed;
    float scale;
    float reserved;
    float2 centre;
    float radius;
    float reserved_tail;
};

struct RoadTrafficPoint {
    float2 xy;
    float along;
    float reserved;
};

StructuredBuffer<RoadTrafficSite> road_traffic_sites : register(t13);
StructuredBuffer<RoadTrafficPoint> road_traffic_points : register(t14);

[numthreads(64, 1, 1)]
void cs_road_traffic(uint3 id : SV_DispatchThreadID) {
    if (id.x >= (uint)road_traffic_info.x) {
        return;
    }
    const RoadTrafficSite site = road_traffic_sites[id.x];
    const float nominal = site.scale * road_traffic_info.z;
    const float nearest = length(eye_zoom.xy - site.centre) - site.radius;
    if (nearest * 0.85 >= nominal * road_traffic_info.y) {
        return;
    }

    const float start = road_traffic_points[site.first].along;
    const float length_along = road_traffic_points[site.last].along - start;
    if (length_along <= 1e-6) {
        return;
    }
    const float phase = frac(site.phase + select_info.w * site.speed / (2.0 * length_along));
    const float along = start + length_along * (1.0 - abs(2.0 * phase - 1.0));
    uint left = site.first;
    uint right = site.last;
    while (right - left > 1u) {
        const uint mid = left + (right - left) / 2u;
        if (road_traffic_points[mid].along <= along) {
            left = mid;
        } else {
            right = mid;
        }
    }
    const RoadTrafficPoint a = road_traffic_points[left];
    const RoadTrafficPoint b = road_traffic_points[right];
    const float t = saturate((along - a.along) / max(b.along - a.along, 1e-6));
    const float2 xy = lerp(a.xy, b.xy, t);
    if (!road_is_land(xy)) {
        return;
    }
    const float3 base = float3(xy, surface_z(xy) + 0.02);
    [unroll] for (int p = 0; p < 6; ++p) {
        if (dot(road_traffic_planes[p].xyz, base) + road_traffic_planes[p].w < -2.0 * nominal) {
            return;
        }
    }
    const float texel_px = road_traffic_info.y / max(distance(eye_zoom.xyz, base), 1e-3);
    const float scale = nominal * smoothstep(0.85, 1.65, nominal * texel_px);
    if (scale <= 0.0) {
        return;
    }

    // RoadTrafficKind: a cart site switches to the sleigh mesh when snow has settled.
    const uint mesh = site.kind == 0u && style_info.x >= 0.72 ? 1u : site.kind;
    const uint count = mesh * kArgsStride + kArgsInstanceCount;
    uint slot;
    model_args.InterlockedAdd(count, 1u, slot);
    if (slot >= road_traffic_capacity[mesh]) {
        uint ignored;
        model_args.InterlockedAdd(count, 0xFFFFFFFFu, ignored);
        return;
    }
    const float2 direction = phase < 0.5 ? b.xy - a.xy : a.xy - b.xy;
    ModelInstance model;
    model.base = base;
    model.height = scale;
    model.shadow = sun_dir.z > 0.0 ? sun_shadow(base + float3(0, 0, 0.2)) : 0.0;
    model.seed = site.seed;
    model.p0 = atan2(direction.y, direction.x);
    model.p1 = 1.0;
    model_out[road_traffic_offsets[mesh] + slot] = model;
}

// Chimney smoke and mist over water (E5-A12, src/engine/smoke_mist.hpp): puffs are quads in the instance pool of
// one mesh; cs_smoke appends the puffs of the lit izbas (from the building sites at t8), cs_mist flat patches along
// the mist sites (t9); vs_puff turns the quad into a billboard (smoke) or a flat patch (mist). Everything depends on
// the site and the time only. Mirrors the constants of smoke_mist.hpp.
cbuffer PuffConstants : register(b5) {
    float4 puff_planes[6];  // (n, d): inside when dot(n, p) + d >= 0
    float4 puff_info;       // x = building site count, y = pixels of one texel at distance 1, z = smoke, w = mist strength
    float4 puff_misc;       // x = share of chimneys that smoke, y = mist site count, z = pool capacity, w = capture
};

struct MistSite {
    float2 xy;
    float2 dir;     // unit direction the patch is stretched along
    float length;   // half length (texels)
    float seed;
    float kind;     // 0 river, 1 lake
    float width;    // 0..1
};

StructuredBuffer<MistSite> mist_sites : register(t9);

static const float kRankSmoke[5] = {0.85, 0.95, 1.0, 1.1, 1.2};

bool puff_in_view(float3 centre, float radius) {
    [unroll] for (int i = 0; i < 6; ++i) {
        if (dot(puff_planes[i].xyz, centre) + puff_planes[i].w < -radius) {
            return false;
        }
    }
    return true;
}

void puff_append(ModelInstance t, inout uint capture_count) {
    const uint capacity = (uint)puff_misc.z;
    if (puff_misc.w > 0.0) {
        if (capture_count < capacity) {
            model_out[capture_count] = t;
            ++capture_count;
        }
        return;
    }
    uint slot;
    model_args.InterlockedAdd(kArgsInstanceCount, 1u, slot);
    if (slot >= capacity) {
        uint ignored;
        model_args.InterlockedAdd(kArgsInstanceCount, 0xFFFFFFFFu, ignored);
        return;
    }
    model_out[slot] = t;
}

float2 puff_wind() {
    float2 w = paint_info.yz;
    if (dot(w, w) < 0.01) {
        w = float2(0.35, -0.2);  // no wind on the map: a faint general drift
    }
    return w;
}

void emit_smoke(uint index, inout uint capture_count) {
    const BuildingSite s = building_sites[index];
    const uint kind = (uint)(s.kind + 0.5);
    if (kind != 0u && kind != kRaisedIzbaKind) {
        return;  // izbas only
    }
    const uint rank = min((uint)(s.rank + 0.5), 4u);
    if (frac(s.seed * 91.7) >= min(puff_misc.x * kRankSmoke[rank], 0.95)) {
        return;  // a cold chimney
    }
    const float sz = s.size;
    const float surface = surface_z(s.xy);
    const float3 eye = eye_zoom.xyz;
    const float d = max(distance(eye, float3(s.xy, surface)), 1.0e-3);
    const float texel_px = puff_info.y / d;
    const float fade = smoothstep(3.0, 6.0, texel_px) * puff_info.z;
    if (fade <= 0.0 || !puff_in_view(float3(s.xy, surface + 2.0 * sz), 4.0 * sz + 2.0)) {
        return;
    }
    const float2 cs = float2(cos(s.turn), sin(s.turn));
    const float2 local = float2(0.21 * s.length, 0.0) * sz;  // the chimney of the izba model
    const float3 chimney = float3(s.xy + float2(local.x * cs.x - local.y * cs.y, local.x * cs.y + local.y * cs.x),
                                  surface + 1.0 * sz);
    const float2 wind = puff_wind();
    const float time = select_info.w;
    [unroll] for (int i = 0; i < 3; ++i) {
        const float age = frac(time / 6.0 + frac(s.seed * 7.13) + (float)i / 3.0);
        ModelInstance t;
        t.base = float3(chimney.xy + wind * (age * (1.0 + 0.7 * sz)), chimney.z + (0.3 + 4.2 * age) * max(sz, 0.7));
        t.height = max(sz, 0.7) * (0.45 + 1.1 * age) * (1.0 + 0.08 * rank);
        t.shadow = fade * smoothstep(0.0, 0.1, age) * pow(1.0 - age, 1.2) * 1.2;
        t.seed = frac(s.seed + (float)i * 0.31);
        t.p0 = 0.0;
        t.p1 = age;
        puff_append(t, capture_count);
    }
}

void emit_mist(uint index, inout uint capture_count) {
    const MistSite m = mist_sites[index];
    const float surface = surface_z(m.xy);
    const float d = max(distance(eye_zoom.xyz, float3(m.xy, surface)), 1.0e-3);
    const float texel_px = puff_info.y / d;
    const float fade = smoothstep(1.0, 2.5, texel_px) * puff_info.w;
    if (fade <= 0.0 || !puff_in_view(float3(m.xy, surface), m.length + 1.0)) {
        return;
    }
    const float time = select_info.w;
    // The patches breathe slowly and drift a little with the wind.
    const float breathe = 0.65 + 0.35 * sin(time * 0.23 + m.seed * 40.0);
    ModelInstance t;
    t.base = float3(m.xy + puff_wind() * (0.8 * sin(time * 0.11 + m.seed * 25.0)), surface + 0.12);
    t.height = m.length * 1.25 * (0.85 + 0.3 * frac(m.seed * 5.3));
    t.shadow = fade * breathe * 1.6 * lerp(0.5, 1.0, m.width) * (m.kind > 0.5 ? 0.85 : 1.0);
    t.seed = m.seed;
    t.p0 = 1.0;
    t.p1 = atan2(m.dir.y, m.dir.x);
    puff_append(t, capture_count);
}

void emit_puffs(uint index, bool mist, inout uint capture_count) {
    if (mist) {
        emit_mist(index, capture_count);
    } else {
        emit_smoke(index, capture_count);
    }
}

void place_puffs(uint index, bool mist) {
    const uint site_count = (uint)(mist ? puff_misc.y : puff_info.x);
    if (puff_misc.w > 0.0) {
        if (index != 0u) {
            return;
        }
        // A single lane compacts in site order for capture. The mist pass appends after smoke.
        // The indirect draw reads only the prefix initialized in these passes.
        uint count = model_args.Load(kArgsInstanceCount);
        [loop] for (uint site = 0u; site < site_count && count < (uint)puff_misc.z; ++site) {
            emit_puffs(site, mist, count);
        }
        model_args.Store(kArgsInstanceCount, count);
    } else if (index < site_count) {
        uint unused = 0u;
        emit_puffs(index, mist, unused);
    }
}

[numthreads(64, 1, 1)]
void cs_smoke(uint3 id : SV_DispatchThreadID) {
    place_puffs(id.x, false);
}

[numthreads(64, 1, 1)]
void cs_mist(uint3 id : SV_DispatchThreadID) {
    place_puffs(id.x, true);
}

struct PuffOut {
    float4 pos : SV_Position;
    float3 world : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 info : TEXCOORD2;  // x = alpha, y = seed, z = mode, w = age (smoke)
};

PuffOut vs_puff(ModelVertexIn v, uint instance : SV_InstanceID) {
    const ModelInstance t = model_instances[instance];
    float3 world;
    if (t.p0 < 0.5) {
        // Smoke: a billboard facing the camera (the rows of the view-projection are its right and up axes).
        const float3 right = normalize(view_proj[0].xyz);
        const float3 up = normalize(view_proj[1].xyz);
        world = t.base + (right * v.pos.x + up * v.pos.y) * t.height;
    } else {
        // Mist: lying on the water, long along the river.
        const float2 cs = float2(cos(t.p1), sin(t.p1));
        const float2 local = float2(v.pos.x, v.pos.y * 0.7) * t.height;
        world = t.base + float3(local.x * cs.x - local.y * cs.y, local.x * cs.y + local.y * cs.x, 0.0);
    }
    PuffOut o;
    o.pos = mul(view_proj, float4(world, 1.0));
    o.world = world;
    o.uv = v.pos.xy;
    o.info = float4(t.shadow, t.seed, t.p0, t.p1);
    return o;
}

cbuffer SkyConstants : register(b2) {
    row_major float4x4 inv_view_proj;
    float4 sky_high;  // rgb = sky above the horizon (before grading)
    float4 sky_gold;  // rgb = gold clouds (before grading), a = strength 0..1
};

// The sea and the upper surface of the map share z = 0. Reconstruct the camera ray at the
// *pixel*, not at the emitter: a rain streak can straddle the edge and a flake is near the eye.
float3 desk_ray(float2 ndc) {
    const float4 far_point = mul(inv_view_proj, float4(ndc, 1.0, 1.0));
    return normalize(far_point.xyz / far_point.w - eye_zoom.xyz);
}

float2 desk_xy(float3 dir, float elevation) {
    return eye_zoom.xy + dir.xy * ((elevation - eye_zoom.z) / min(dir.z, -1.0e-5));
}

float map_edge_distance(float2 xy) {
    const float2 edge = max(-xy, xy - map_info.xy);
    return length(max(edge, 0.0)) + min(max(edge.x, edge.y), 0.0);
}

// One translucent weather layer in the landscape, below all map typography.
// Its world-space projection gives parallax even in the overhead view.
struct CloudOut {
    float4 pos : SV_Position;
    float2 xy : TEXCOORD0;
};

CloudOut vs_cloud_layer(uint vertex : SV_VertexID) {
    CloudOut o;
    o.xy = float2(vertex & 1u, vertex >> 1u) * map_info.xy;
    o.pos = mul(view_proj, float4(o.xy, season_info.z, 1.0));
    return o;
}

float4 ps_cloud_layer(CloudOut input) : SV_Target {
    const float2 xy = input.xy;
    // Also clip at the *projected* waterline. The layer itself can project past
    // the bevel when looking towards the edge. Never carry weather onto the desk.
    const float2 ground = xy + (xy - eye_zoom.xy) * (season_info.z / max(eye_zoom.z - season_info.z, 1.0));
    const float inside = -max(map_edge_distance(ground), map_edge_distance(xy));
    const float2 p = cloud_uv(xy);
    const float bank = cloud_bank(p);
    const float2 q = cloud_octave(cloud_octave(p));
    const float2 r = cloud_octave(q);
    const float2 s = cloud_octave(r);
    const float2 fw = fwidth(s);
    // Fade the last wisps into the mean before a camera move could make them shimmer.
    const float grain = lerp(value_noise(s), 0.5, smoothstep(0.32, 0.9, max(fw.x, fw.y)));
    const float puff = 0.51 * value_noise(q) + 0.31 * value_noise(r) + 0.18 * grain;
    const float body = 0.69 * bank + 0.31 * puff;
    const float opacity = smoothstep(0.566, 0.79, body) * (0.31 + 0.22 * puff);
    const float veil = 0.055 * smoothstep(0.51, 0.68, body);
    const float alpha = (opacity + veil) * motion_info.z * season_info.w * smoothstep(0.0, 14.0, inside);
    // Use the surface gradient in world space so the bright side always faces
    // the sun. Derivatives are evaluated on every lane, including the soft edge.
    const float2 dx = ddx(xy);
    const float2 dy = ddy(xy);
    const float det = dx.x * dy.y - dx.y * dy.x;
    const float2 slope = (ddx(body) * float2(dy.y, -dy.x) + ddy(body) * float2(-dx.y, dx.x)) *
                         (sign(det) / max(1.0e-6, abs(det)));
    const float highlight = saturate(0.34 + 0.46 * puff - 8.0 * dot(slope, sun_dir.xy));
    const float3 tint = lerp(float3(0.62, 0.70, 0.77), float3(1.0, 0.975, 0.915), highlight);
    const float3 lit = tint * (0.55 * ambient_mul.rgb + 0.45 * sun_color.rgb);
    return float4(saturate(apply_style(lit, input.pos.xy)), alpha * smoothstep(0.0, 0.18, sun_dir.z));
}

void clip_table_weather(float2 pixel) {
    [branch] if (desk_info.x > 0.5) {
        const float3 dir = desk_ray(pixel * view_info.zw * float2(2.0, -2.0) + float2(-1.0, 1.0));
        if (dir.z >= 0.0 || map_edge_distance(desk_xy(dir, 0.0)) > 0.0) {
            discard;
        }
    }
}

float4 ps_puff(PuffOut input) : SV_Target {
    clip_table_weather(input.pos.xy);
    const float time = select_info.w;
    const float r = length(input.uv);
    if (r >= 1.0) {
        discard;
    }
    const float n = 0.5 + 0.5 * sin(input.uv.x * 3.1 + input.info.y * 40.0 + time * 0.4) * sin(input.uv.y * 2.7 + input.info.y * 23.0 - time * 0.3);
    const float soft = smoothstep(0.0, 1.0, 1.0 - r);
    const float alpha = min(input.info.x * soft * (0.55 + 0.9 * n), 0.7);
    const float lit = saturate(sun_dir.z * 6.0);
    float3 color;
    if (input.info.z < 0.5) {
        const float3 smoke = lerp(float3(0.42, 0.40, 0.39), float3(0.30, 0.30, 0.33), input.info.w);
        color = smoke * (0.55 * ambient_mul.rgb + 0.6 * sun_color.rgb * lit + 0.1);
    } else {
        color = float3(0.84, 0.88, 0.92) * (0.6 * ambient_mul.rgb + 0.45 * sun_color.rgb * lit + 0.15);
    }
    return float4(finish(color, input.world, input.pos.xy).rgb, alpha);
}

// Sky behind the map (E5-A5, docs/dev/map-art-direction.md section 9): a fullscreen triangle drawn after the
// terrain at the far plane, so only the pixels the landscape did not cover are shaded. The colour depends on
// the elevation of the view ray: the horizon (and everything below it, i.e. the ground beyond the map edge) is
// the haze colour of the terrain, the sky above it turns slightly lighter, and on the sunset side a narrow band
// of gold clouds lies along the horizon. The result goes through the same grading and vignette as the terrain.
struct SkyOut {
    float4 pos : SV_Position;
    float2 ndc : TEXCOORD0;
};

SkyOut vs_sky(uint id : SV_VertexID) {
    const float2 corner = float2((id << 1) & 2, id & 2);  // (0,0) (2,0) (0,2): one triangle covers the screen
    SkyOut o;
    o.ndc = corner * 2.0 - 1.0;
    o.pos = float4(o.ndc, 1.0, 1.0);
    return o;
}

// Analytic solid geometry, in terrain texels. The map is a shallow slab, with a thin
// unprinted margin, supported by the lower oak plane. A screen-space frame would have
// neither foreshortening nor a visible cut edge on the camera-facing sides.
float2 oak_coordinates(float2 uv) {
    return 1.0 - abs(frac(uv * 0.5) * 2.0 - 1.0);
}

float3 matte_oak(float2 uv, float2 dx, float2 dy, float3 view) {
    // Mip gradients come from the unfurled plane. Mirroring the grain must not produce a seam.
    const float3 wood = desk_oak.SampleGrad(linear_clamp, oak_coordinates(uv), dx, dy).rgb;
    const float step_uv = max(1.0 / 1024.0, max(length(dx), length(dy)));
    const float r = desk_oak.SampleGrad(linear_clamp, oak_coordinates(uv + float2(step_uv, 0.0)), dx, dy).r;
    const float b = desk_oak.SampleGrad(linear_clamp, oak_coordinates(uv + float2(0.0, step_uv)), dx, dy).r;
    const float2 slope = (float2(r, b) - wood.rr) * (1.45 / (1024.0 * step_uv));
    const float3 normal = normalize(float3(-slope, 1.0));
    const float3 light = normalize(float3(-0.55, -0.74, 0.83));
    const float3 halfway = normalize(light + view);
    const float rough = clamp(0.90 - wood.r * 0.39, 0.64, 0.94);
    const float a2 = rough * rough * rough * rough;
    const float nh = saturate(dot(normal, halfway));
    const float nl = saturate(dot(normal, light));
    const float nv = saturate(dot(normal, view));
    const float den = nh * nh * (a2 - 1.0) + 1.0;
    const float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    const float visibility = 0.25 / (lerp(nl, 1.0, k) * lerp(nv, 1.0, k));
    const float fresnel = 0.036 + 0.964 * pow(1.0 - saturate(dot(view, halfway)), 5.0);
    const float spec = nl * fresnel * a2 * visibility / (3.141593 * den * den);
    const float3 albedo = wood * wood * float3(0.84, 0.78, 0.72);
    return sqrt(max(0.0, albedo * (0.32 + nl * 0.91) + spec * float3(1.0, 0.79, 0.53)));
}

float3 desk_surface(float3 dir, float2 surface, float2 table, float2 uv, float2 dx, float2 dy,
                    float aa, float2 ndc) {
    const float thickness = -desk_info.y;
    const float rim = thickness * 1.5;
    const float dist = map_edge_distance(surface);
    const float edge = map_edge_distance(table) - rim;
    const float2 light_delta = thickness * float2(1.25, 1.55);
    const float shade = 1.0 - smoothstep(-thickness, 2.4 * thickness, map_edge_distance(table - light_delta) - rim);
    const float contact = exp(-max(edge, 0.0) / (thickness * 3.8));
    const float3 oak = matte_oak(uv, dx, dy, -dir);
    float3 result = oak * (1.0 - 0.48 * shade) * (1.0 - 0.34 * contact);
    // Intersect the extruded vertical faces. The near faces show the laminate strata, the
    // far faces are hidden by the top of the map. Anti-alias at the actual projected width.
    const float2 travel = table - surface;
    const float2 inv_travel = (step(0.0, travel) * 2.0 - 1.0) / max(abs(travel), 1.0e-5);
    const float2 entry = max((-rim - surface) * inv_travel, (map_info.xy + rim - surface) * inv_travel);
    const float2 near_hit = min((-rim - surface) * inv_travel, (map_info.xy + rim - surface) * inv_travel);
    const float t = max(near_hit.x, near_hit.y);
    const float2 hit = lerp(surface, table, saturate(t));
    const float lateral = map_edge_distance(hit) - rim;
    const float visible = step(t, min(entry.x, entry.y) + 1.0e-4) * step(0.0, t) *
                          (1.0 - smoothstep(0.0, aa, lateral));
    const float3 cut = lerp(float3(0.36, 0.24, 0.14), float3(0.72, 0.58, 0.36), 1.0 - saturate(t));
    result = lerp(result, cut, visible);
    const float bevel = smoothstep(rim - 0.4 * thickness - aa, rim + aa, dist);
    const float3 paper = lerp(float3(0.84, 0.75, 0.57), float3(0.54, 0.40, 0.24), bevel);
    result = lerp(result, paper, 1.0 - smoothstep(rim - aa * 0.5, rim + aa * 0.5, dist));
    // Keep the table in steady, warm light. Winter exposure, fog and political colours belong to the map.
    return saturate(result * (1.0 - 0.18 * smoothstep(0.72, 1.9, dot(ndc, ndc))));
}

float4 ps_sky(SkyOut input) : SV_Target {
    const float3 dir = desk_ray(input.ndc);
    [branch] if (desk_info.x > 0.5) {
        const float2 surface = desk_xy(dir, 0.0);
        const float2 table = desk_xy(dir, desk_info.y);
        const float2 uv = table * float2(0.78, 1.0) / desk_info.z;
        const float2 dx = ddx(uv);
        const float2 dy = ddy(uv);
        const float dist = map_edge_distance(surface);
        const float aa = max(fwidth(dist), 0.001);
        [branch] if (dir.z < -1.0e-5 && dist > 0.0 && eye_zoom.z > 0.0) {
            return float4(desk_surface(dir, surface, table, uv, dx, dy, aa, input.ndc), 1.0);
        }
    }
    [branch] if (desk_info.w < 0.5) {
        discard;  // Preserve the clear background of captures/test scenes with the sky disabled.
    }
    const float elevation = degrees(asin(clamp(dir.z, -1.0, 1.0)));  // above the horizon, negative below

    // Angle between the view ray and the sun around the vertical axis; +-pi (the noise seam) is opposite the sun.
    const float2 flat_dir = dir.xy / max(length(dir.xy), 1e-4);
    const float2 flat_sun = sun_dir.xy / max(length(sun_dir.xy), 1e-4);
    const float rel = atan2(flat_dir.x * flat_sun.y - flat_dir.y * flat_sun.x, dot(flat_dir, flat_sun));
    const float side = smoothstep(-0.35, 1.0, cos(rel));  // 1 towards the sun, 0 away from it

    float3 c = lerp(scene_haze(), sky_high.rgb, smoothstep(0.0, 22.0, elevation));

    // Gold clouds: a band along the horizon broken into long streaks (noise stretched along the horizon).
    const float band = exp(-pow((elevation - 1.5) / (elevation < 1.5 ? 8.0 : 4.0), 2.0));  // narrow above, soft below
    const float streaks = 0.55 + 0.45 * (value_noise(float2(rel * 9.0, elevation * 0.45)) * 0.65 +
                                          value_noise(float2(rel * 23.0, elevation * 1.1)) * 0.35);
    c = lerp(c, sky_gold.rgb, saturate(sky_gold.a * side * band * streaks));

    // A little noise hides the 8-bit banding of the very soft gradient.
    c += (hash21(input.pos.xy) - 0.5) * (1.0 / 255.0);
    return float4(saturate(apply_style(c, input.pos.xy)), 1.0);
}


// E36-T06: sample a moving world-space grid only around the camera. Camera motion changes which cells
// are visited, while the date and the world cell fix each particle's jitter. Fade out at the edge shared
// by consecutive neighborhoods so no visible particle pops in as the grid moves by one cell.
struct PrecipitationOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float4 color : COLOR0;
};

PrecipitationOut vs_precipitation(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    const bool snow = precipitation_grid.z == 0;
    const bool drizzle = precipitation_grid.z == 2;
    const float cell_size = 5.0;
    const float time = select_info.w;
    const float3 velocity = float3(paint_info.yz * (snow ? 1.2 : 5.5), snow ? -3.2 : drizzle ? -16.0 : -25.0);
    const float3 travel = velocity * time;
    const float3 center = eye_zoom.xyz + view_proj[3].xyz * 24.0;
    const uint side = precipitation_grid.x;
    const uint stride = precipitation_grid.y;
    const uint columns = side / stride;
    const uint row = instance / columns;
    int3 cell = int3(floor((center - travel) / cell_size)) - int(side / 2);
    cell += int3((instance % columns) * stride, row % side, row / side);
    // Keep the same subset of world cells as the camera moves. The half-density grid is a subset of full.
    cell.x += int(uint(-(cell.x + cell.y + cell.z)) % stride);

    uint seed = tree_hash(uint2(cell.xy) ^ uint2(uint(cell.z), precipitation_grid.w));
    const float jitter_x = next_unit(seed);
    const float jitter_y = next_unit(seed);
    const float jitter_z = next_unit(seed);
    const float size = next_unit(seed);
    const float opacity = next_unit(seed);
    float3 world = (float3(cell) + float3(jitter_x, jitter_y, jitter_z)) * cell_size + travel;
    if (snow) {
        world.xy += float2(-paint_info.z, paint_info.y) * (0.4 * sin(time * 2.4 + opacity * 6.2831853));
    }

    const float3 offset = abs(world - center);
    const float edge = max(offset.x, max(offset.y, offset.z));
    float4 clip = mul(view_proj, float4(world, 1.0));
    PrecipitationOut o = (PrecipitationOut)0;
    if (clip.w <= 5.0 || edge >= 24.0) {
        return o;
    }
    const float fade = (1.0 - smoothstep(18.0, 24.0, edge)) * smoothstep(5.0, 10.0, clip.w);
    const float alpha = weather_strength * fade * lerp(0.65, 1.0, opacity);
    const float light = lerp(0.45, 1.0, saturate(sun_dir.z * 6.0));
    const float2 corner = float2(vertex & 1, vertex >> 1) * 2.0 - 1.0;
    const float pixel_scale = clamp(24.0 / clip.w, 0.65, 1.8) * (view_info.y / 1080.0);
    float2 pixels;
    if (snow) {
        pixels = corner * lerp(1.7, 3.7, size);
        o.color = float4(float3(0.90, 0.93, 0.97) * light, alpha * 0.75);
    } else {
        const float4 motion = mul(view_proj, float4(velocity, 0.0));
        const float2 axis = (motion.xy - clip.xy * (motion.w / clip.w)) * view_info.xy;
        const float2 along = axis * rsqrt(max(dot(axis, axis), 1.0e-6));
        const float2 across = float2(along.y, -along.x);
        pixels = across * (corner.x * lerp(0.85, 1.45, size)) +
                 along * (corner.y * lerp(3.0, 8.5, size) * (drizzle ? 0.55 : 1.0));
        o.color = float4(float3(0.75, 0.81, 0.88) * light, alpha * (drizzle ? 0.30 : 0.52));
    }
    clip.xy += pixels * (2.0 * pixel_scale * view_info.zw * clip.w);
    // At overview zoom the terrain's near plane recedes. Particles on its camera side are in front
    // of all visible scene geometry, so pin their depth to that plane to keep the near layer visible.
    clip.z = max(clip.z, 0.0);
    o.pos = clip;
    o.uv = corner;
    return o;
}

float4 ps_precipitation(PrecipitationOut input) : SV_Target {
    clip_table_weather(input.pos.xy);
    const float falloff = saturate(1.0 - dot(input.uv, input.uv));
    return float4(input.color.rgb, input.color.a * falloff * falloff);
}
