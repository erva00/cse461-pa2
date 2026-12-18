# CSE 461 – Programming Assignment 2: The Professor's Office

A real-time OpenGL 3.3 (core profile) application written in C++. It loads a scene from an XML file and lets the user walk around a 3D office in free-fly mode, with Blinn-Phong lighting, textures, dual-texture blending, real-time shadow mapping and bounding-box collision.

## Build and Run

Tested on Ubuntu Linux.

```bash
# dependencies
sudo apt install build-essential cmake libglfw3-dev libglm-dev libtinyxml2-dev

# build
mkdir -p build && cd build
cmake ..
make
cd ..

# run (the XML path is a command-line argument)
./build/pa2 scene.xml
```

If the desktop session is unstable under Wayland, run with `WAYLAND_DISPLAY= ./build/pa2 scene.xml` to use X11.

Shaders are loaded at runtime from the `shaders/` folder (path set by CMake), so a shader edit only needs a restart, not a rebuild.

## Controls

| Input | Action |
|---|---|
| Mouse movement | Look around (FPS style, pitch limited to ±89°) |
| Scroll wheel | Zoom in / out (changes the field of view, 10°–100°) |
| W / ↑, S / ↓ | Move forward / backward along the viewing direction (free-fly, includes up/down) |
| A / ←, D / → | Move left / right |
| ESC | Quit |

The current FPS is shown in the window title.

## Project Structure

```
CMakeLists.txt
scene.xml              my scene
src/main.cpp           window, input, camera, collision, shadow pass and render loop
src/scene.h/.cpp       data structures, XML parsing, OBJ loader, texture loader
src/stb_impl.cpp       stb_image implementation unit
shaders/phong.vert     transforms vertices, passes world position, normal and UV
shaders/phong.frag     Blinn-Phong lighting, shadows, texture blending
shaders/shadow.vert    depth-only pass from the light's point of view
shaders/shadow.frag
models/                .obj files and their .blend sources (modelled by me in Blender)
textures/              photos taken by me (wall, wood, sky, chair)
external/glad/         OpenGL loader
screenshots/
```

## Scene

A professor's office (20 m × 20 m × 6 m room) containing:

- **room** – the enclosing shell, normals flipped inwards, `collidable=false`
- **desk** – tabletop and four legs
- **chair** – seat, four legs and backrest; used for **4 instances** (three student chairs at different positions and scales, rotated 180° to face the desk, and the professor's chair)
- **globe** – base, stand and sphere on the desk, **continuously rotating** around the Y axis at 45°/s
- **painting** – a thin panel on the back wall showing my sunset photo (rotated and scaled in the XML so the photo stands upright with a 4:3 ratio)

All five models were modelled in Blender (`models/*.blend`) and exported as Wavefront OBJ (Y up, −Z forward, with UVs and normals, triangulated). No geometry is generated in code.

Five materials are used: blended wall (1), wood desk (2), striped-wood chair (3), shiny globe (4), matte painting (5).

## Where to Find Each Requirement in the Code

| # | Requirement | File → function |
|---|---|---|
| 1 | XML path from the command line | `main.cpp → main` (`argv[1]`), `scene.cpp → loadScene` |
| 2 | Bounded 3D world | `scene.xml` (room shell), `scene.worldBoundsMin/Max` |
| 3 | Perspective projection | `main.cpp → drawScene` (`glm::perspective`) |
| 4 | Depth buffer | `main.cpp → main` (`glEnable(GL_DEPTH_TEST)`) |
| 5 | OBJ models | `scene.cpp → loadObjFile`, `models/*.obj` + `*.blend` |
| 6 | Instancing and rotation | `scene.cpp → loadScene` (instances), `main.cpp → updateModelMatrices` |
| 7 | Textures and blending | `scene.cpp → loadTexture`, `main.cpp → sendMaterialToShader`, `phong.frag → main` (`mix`) |
| 8 | Blinn-Phong shading | `phong.vert`, `phong.frag → main` (`halfVector`) |
| 9 | Materials | `scene.cpp → loadScene` (materials), `main.cpp → sendMaterialToShader` |
| 10 | Mouse look and zoom | `main.cpp → onMouseMove`, `onScroll`, `getCameraFront` |
| 11 | WASD / arrows, ESC | `main.cpp → moveCameraWithKeyboard` |
| 12 | Point and directional lights | `main.cpp → sendLightsToShader`, `phong.frag → main` |
| 13 | Shadow mapping | `main.cpp → createShadowMap`, `computeLightMatrices`, `drawShadowMaps`; `phong.frag → calculateShadow` |
| 14 | Bounding-box hit test | `scene.cpp → computeHitBox`, `computeRotatingHitBox`; `main.cpp → isCameraPositionAllowed`, `isMovingOut` |
| 15 | Frame-rate independence | `main.cpp → main` (`deltaTime`, `elapsedTime`) |
| 16 | FPS | `main.cpp → showFpsInTitle` |

## Implementation Details

### Scene loading
`loadScene` (scene.cpp) parses the XML with TinyXML-2. Relative paths for `<objfile>` and `<texture>` are resolved against the directory of the XML file. Meshes are loaded once and shared by all their instances. Each instance's model matrix is built by multiplying its transformation tokens left to right, so `t1 r1 s1` gives `M = T1 · R1 · S1` (scale applied first).

### OBJ loader
`loadObjFile` reads `v`, `vt`, `vn` and `f` lines (supports `v/vt/vn`, `v//vn`, `v/vt`, `v`, negative indices, polygons are fan-triangulated). Every vertex is stored as 8 floats (position, normal, UV) in a VBO; a VAO describes the layout. The loader also stores the mesh's local min/max bounds.

### Camera
View matrix from `glm::lookAt`, projection from `glm::perspective` using the XML fov, near/far distances and the window aspect ratio. Initial yaw and pitch are computed from the gaze vector (`setupCamera`). Mouse movement changes yaw/pitch (`onMouseMove`, `getCameraFront`); the scroll wheel changes the fov (`onScroll`).

### Lighting (Blinn-Phong, per fragment)
For every fragment (`phong.frag`; ka, kd, ks are the uniforms `materialAmbient`, `materialDiffuse`, `materialSpecular`):

- ambient: `ka · I_ambient`
- point light: irradiance `E = I / d²`
- directional light: `E = I`, light arrives from `−normalize(direction)`
- diffuse: `kd · max(0, N·L) · E`
- specular: `ks · max(0, N·H)^p · E`, with `H = normalize(L + V)`

The sum is divided by 255 and clamped to [0, 1]. Normals are transformed with the inverse-transpose of the model matrix so that scaling does not distort them. If a surface is seen from behind, its normal is flipped (two-sided lighting).

### Textures and blending
Images are loaded with stb_image (flipped vertically to match OpenGL's bottom-left UV origin), with mipmaps and repeat wrapping.

- `C_texture = (1 − α) · C_tex1 + α · C_tex2` where α = `textureblend` (the room blends wall + wood with α = 0.3)
- `C_final = (1 − t) · C_shaded + t · C_texture` where t = `texturefactor`

A single-texture material simply binds the same texture to both units (`sendMaterialToShader`).

### Shadow mapping
Two render passes per frame:

1. **Depth pass** (`drawShadowMaps`): for each directional light (shadows for up to 4; up to 8 directional and 16 point lights are lit), the scene is rendered from the light into one layer of a 2048×2048 depth texture array. An orthographic projection covering the world bounds is used (`computeLightMatrices`), since directional light rays are parallel. Polygon offset reduces shadow acne. The enclosing room shell (a `collidable=false` instance whose bounding box contains the initial camera position) is skipped in this pass (`findShadowCasters`); otherwise its ceiling would block all light from entering the closed room. Every other object, including animated ones, casts shadows.
2. **Main pass** (`drawScene`, `calculateShadow` in phong.frag): each fragment is transformed into light space and its depth is compared with the stored depth (with a slope-scaled bias). A 3×3 PCF kernel softens the shadow edges.

Because the shadow map is re-rendered every frame using the current (animated) model matrices, the rotating globe's shadow updates in real time.

### Bounding-box hit test
The test is done with boxes, not triangles. At load time, for each collidable instance, the 8 corners of the mesh's local bounding box are transformed by the instance's initial model matrix and the component-wise min/max gives a world-space AABB (`computeHitBox`). For **animated** collidable instances the box is also computed once, but it covers the whole turn (`computeRotatingHitBox`): during the rotation each transformed corner moves on a circle around the rotation axis, and the box contains all 8 circles (a circle of radius r around a unit axis a has half size r·√(1 − a_i²) on world axis i). So the rotating object can never turn into the camera. When the camera moves (`moveCameraWithKeyboard`), each axis of the movement is tried separately; if the new position is inside any AABB (expanded by a 0.25 m margin) or outside the world bounds (shrunk by the same margin), that part of the movement is reverted (`isCameraPositionAllowed`). This lets the camera slide along walls instead of stopping completely. If the camera is already inside a box (for example the XML places it there), only moves that go away from the middle of that box are allowed (`isMovingOut`), so the camera can step out but can not walk through the object. The movement time step is capped at 0.1 s, so one very slow frame can not make the camera jump through a thin object.

### Robustness for unseen scenes
- The camera works with any `up` vector (e.g. Z-up scenes): yaw turns around `up`, pitch tilts towards it.
- If the camera starts inside a box or outside the world bounds, it is allowed to move out (but not further in) instead of being stuck.
- Missing or broken files (OBJ, image) and unknown ids are reported and skipped; the rest of the scene still loads.
- Paths and values are trimmed, so line breaks or spaces inside XML tags are fine; unreadable numbers fall back to defaults.
- `collidable` accepts `false`, `False`, `FALSE` or `0`. Zero-length axes/directions fall back to safe defaults.

### Anti-aliasing and frame-rate independence
Edges are smoothed with 4× MSAA (`GLFW_SAMPLES` + `GL_MULTISAMPLE`).

Movement is `direction × speed × Δt` (3 m/s) and the animation angle is `speed × elapsed time`, so the result is the same at any frame rate. The animation rotation (`updateModelMatrices`) is applied to the finished object (after the XML scale and rotation), around the given world axis through the object's own origin: `M_anim = T(p) · R(angle, axis) · T(−p) · M`, where `p` is the position of the object's origin. Because it comes after the scale, the object rotates as a solid body even with a non-uniform scale such as `3 0.5 0.5`. On my laptop (Intel UHD Graphics) the scene runs at about 70 FPS, well above the required 30 FPS (see the counter in the title bar).

## Screenshots

![Overview](screenshots/1.png)
![Desk and globe with shadows](screenshots/2.png)
![Painting](screenshots/3.png)
![Top view](screenshots/4.png)
