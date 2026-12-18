// main.cpp
// This file opens the window, moves the camera, checks collisions, makes shadows and draws the scene.

#include <glad/gl.h>                     // OpenGL functions
#include <GLFW/glfw3.h>                  // window, keyboard, mouse
#include <glm/glm.hpp>                   // vectors and matrices
#include <glm/gtc/matrix_transform.hpp>  // translate, rotate, lookAt, perspective...
#include <glm/gtc/type_ptr.hpp>          // send a glm matrix to OpenGL

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

#include "scene.h"

// ==================== SETTINGS ====================
const float MOVE_SPEED = 3.0f;        // camera speed, meters per second
const float MOUSE_SENSITIVITY = 0.1f; // how many degrees we turn for 1 pixel of mouse move
const float CAMERA_MARGIN = 0.25f;    // the camera can not come closer than this to a box
const int SHADOW_SIZE = 2048;         // shadow map size in pixels; bigger = sharper but slower
const int MAX_POINT_LIGHTS = 16;      // must be the same as MAX_POINT in phong.frag
const int MAX_DIR_LIGHTS = 8;         // must be the same as MAX_DIR in phong.frag
const int MAX_SHADOW_LIGHTS = 4;      // only the first 4 directional lights get shadows

// ==================== GLOBAL VARIABLES ====================
Scene scene;                      // everything we read from the XML
glm::vec3 camPos;                 // where the camera is now
glm::vec3 worldUp;                // the "up" direction from the XML
glm::vec3 baseForward, baseRight; // start "forward" and "right" directions, flat (90° to up)
float yaw = 0.0f, pitch = 0.0f;   // yaw = turn left/right, pitch = look up/down, in degrees
float fov = 60.0f;                // field of view in degrees; the scroll wheel changes it
double lastMouseX = 0, lastMouseY = 0; // mouse position in the last frame
bool firstMouse = true;           // true = ignore the next mouse move

// ==================== SHADER HELPERS ====================

// Read a whole text file into a string.
static std::string readFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) { std::cerr << "Dosya acilamadi: " << path << "\n"; return ""; }
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

// Compile one shader file (vertex or fragment). If there is an error, print it.
static unsigned int compileShader(GLenum type, const std::string& path) {
    std::string src = readFile(path);
    const char* c = src.c_str();
    unsigned int s = glCreateShader(type);
    glShaderSource(s, 1, &c, nullptr);   // give the code to OpenGL (kodu OpenGL'e ver)
    glCompileShader(s);                  // compile it on the GPU driver
    int ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048]; glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::cerr << "Shader derleme hatasi (" << path << "):\n" << log << "\n";
    }
    return s;
}

// Find a shader file: first in the folder CMake gave us, if not there, in "shaders/" here.
static std::string shaderPath(const std::string& name) {
    std::string p = std::string(SHADER_DIR) + name;
    if (std::ifstream(p).good()) return p;
    return "shaders/" + name;
}

// Make a shader program = vertex shader + fragment shader linked together.
static unsigned int createProgram(const std::string& vsName, const std::string& fsName) {
    unsigned int vs = compileShader(GL_VERTEX_SHADER, shaderPath(vsName));
    unsigned int fs = compileShader(GL_FRAGMENT_SHADER, shaderPath(fsName));
    unsigned int p = glCreateProgram();
    glAttachShader(p, vs); glAttachShader(p, fs);
    glLinkProgram(p);                    // connect the two shaders
    int ok; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048]; glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        std::cerr << "Shader baglama hatasi:\n" << log << "\n";
    }
    glDeleteShader(vs); glDeleteShader(fs); // the program keeps a copy, we can delete these
    return p;
}

// A "uniform" is a value we send from C++ to the shader (like light position or color).
// loc() finds where a uniform is. We remember the answer, so we do not ask again every frame (faster).
static GLint loc(unsigned int p, const std::string& n) {
    static std::map<std::pair<unsigned int, std::string>, GLint> cache;
    auto key = std::make_pair(p, n);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    return cache[key] = glGetUniformLocation(p, n.c_str());
}
// Short helper functions to send different types to the shader.
static void setMat4(unsigned int p, const std::string& n, const glm::mat4& m) { glUniformMatrix4fv(loc(p, n), 1, GL_FALSE, glm::value_ptr(m)); }
static void setMat3(unsigned int p, const std::string& n, const glm::mat3& m) { glUniformMatrix3fv(loc(p, n), 1, GL_FALSE, glm::value_ptr(m)); }
static void setVec3(unsigned int p, const std::string& n, const glm::vec3& v) { glUniform3fv(loc(p, n), 1, glm::value_ptr(v)); }
static void setFloat(unsigned int p, const std::string& n, float v) { glUniform1f(loc(p, n), v); }
static void setInt(unsigned int p, const std::string& n, int v) { glUniform1i(loc(p, n), v); }

// ==================== CAMERA ====================

// The direction the camera looks at, made from yaw and pitch.
// yaw turns us on the flat ground (around "up"). pitch tilts us up or down.
// This works even if "up" is not Y (for example a Z-up scene).
static glm::vec3 cameraFront() {
    float y = glm::radians(yaw), p = glm::radians(pitch);                    // degrees -> radians (derece -> radyan)
    glm::vec3 horizontal = cosf(y) * baseForward + sinf(y) * baseRight;    // flat direction
    return glm::normalize(cosf(p) * horizontal + sinf(p) * worldUp);       // add the up/down part
}

// ==================== HIT TEST ====================

// Is this camera position allowed?
// No if it is outside the world bounds. No if it is inside any collidable box. Otherwise yes.
static bool isValidPosition(const glm::vec3& p) {
    glm::vec3 m(CAMERA_MARGIN);
    // outside the world (with a small margin)?
    if (glm::any(glm::lessThan(p, scene.worldMin + m)) || glm::any(glm::greaterThan(p, scene.worldMax - m)))
        return false;
    for (const Instance& inst : scene.instances) {
        if (!inst.collidable) continue;                        // skip things like the room shell
        glm::vec3 lo = inst.boxMin - m, hi = inst.boxMax + m;  // make the box a little bigger
        if (p.x > lo.x && p.x < hi.x && p.y > lo.y && p.y < hi.y && p.z > lo.z && p.z < hi.z)
            return false;                                      // inside the box
    }
    return true;
}

// We are already in a bad place: a rotating object turned into the camera, or the XML put the camera
// inside a box or outside the world. Then a move is OK only if it goes OUT: away from the middle of
// every box we are in, and toward the middle of the world if we are outside it.
// Without this rule the camera could walk straight through a rotating object.
static bool movesOut(const glm::vec3& from, const glm::vec3& to) {
    glm::vec3 m(CAMERA_MARGIN);
    glm::vec3 worldCenter = (scene.worldMin + scene.worldMax) * 0.5f;
    bool outsideWorld = glm::any(glm::lessThan(from, scene.worldMin + m)) || glm::any(glm::greaterThan(from, scene.worldMax - m));
    if (outsideWorld && glm::distance(to, worldCenter) > glm::distance(from, worldCenter))
        return false;                                          // going even further out of the world
    for (const Instance& inst : scene.instances) {
        if (!inst.collidable) continue;
        glm::vec3 lo = inst.boxMin - m, hi = inst.boxMax + m;
        bool inside = from.x > lo.x && from.x < hi.x && from.y > lo.y && from.y < hi.y && from.z > lo.z && from.z < hi.z;
        glm::vec3 center = (inst.boxMin + inst.boxMax) * 0.5f;
        if (inside && glm::distance(to, center) <= glm::distance(from, center))
            return false;                                      // going deeper into this box
    }
    return true;
}

// ==================== INPUT CALLBACKS ====================
// GLFW calls these functions by itself when the mouse moves, the wheel turns, etc.

// Mouse moved -> turn the camera.
static void mouseCallback(GLFWwindow*, double x, double y) {
    if (firstMouse) { lastMouseX = x; lastMouseY = y; firstMouse = false; } // first move: no jump
    float dx = float(x - lastMouseX), dy = float(lastMouseY - y); // how much it moved; screen y grows downwards
    lastMouseX = x; lastMouseY = y;
    yaw += dx * MOUSE_SENSITIVITY;     // left/right
    pitch += dy * MOUSE_SENSITIVITY;   // up/down
    pitch = std::clamp(pitch, -89.0f, 89.0f); // do not let the camera flip over
}

// When the window gets focus back (for example after the screenshot tool) or the mouse comes back in,
// ignore the next mouse move. Otherwise the mouse jump turns the camera suddenly.
static void focusCallback(GLFWwindow*, int focused) { if (focused) firstMouse = true; }
static void cursorEnterCallback(GLFWwindow*, int entered) { if (entered) firstMouse = true; }

// Scroll wheel -> zoom. Smaller fov = zoom in, bigger fov = zoom out.
static void scrollCallback(GLFWwindow*, double, double yoffset) {
    fov = std::clamp(fov - float(yoffset) * 2.0f, 10.0f, 100.0f);
}

// Keyboard -> move the camera. We try x, y and z one by one; a bad move on one axis is undone.
static void processKeyboard(GLFWwindow* w, float dt) {
    if (glfwGetKey(w, GLFW_KEY_ESCAPE) == GLFW_PRESS) glfwSetWindowShouldClose(w, true); // ESC = quit

    glm::vec3 front = cameraFront();                              // where we look
    glm::vec3 right = glm::normalize(glm::cross(front, worldUp)); // right side of the camera
    glm::vec3 move(0.0f);
    // is key a OR key b pressed?
    auto down = [&](int a, int b) { return glfwGetKey(w, a) == GLFW_PRESS || glfwGetKey(w, b) == GLFW_PRESS; };
    if (down(GLFW_KEY_W, GLFW_KEY_UP))    move += front;   // forward
    if (down(GLFW_KEY_S, GLFW_KEY_DOWN))  move -= front;   // back
    if (down(GLFW_KEY_D, GLFW_KEY_RIGHT)) move += right;   // right
    if (down(GLFW_KEY_A, GLFW_KEY_LEFT))  move -= right;   // left
    if (glm::length(move) < 1e-6f) return;                 // no key pressed

    // If one frame was very slow (for example while the window is dragged), do not make one big jump:
    // a big jump could pass through a thin object. At 10 FPS or more this changes nothing.
    dt = std::min(dt, 0.1f);

    // normalize = same speed also when we go diagonal. dt = same speed at any FPS.
    glm::vec3 delta = glm::normalize(move) * MOVE_SPEED * dt;
    for (int axis = 0; axis < 3; ++axis) {   // 0 = x, 1 = y, 2 = z
        glm::vec3 next = camPos;
        next[axis] += delta[axis];
        // Normal case: accept the move if the new place is OK.
        // If we are already in a bad place, accept it only if it takes us out (see movesOut).
        bool ok = isValidPosition(camPos) ? isValidPosition(next) : movesOut(camPos, next);
        if (ok) camPos = next;
    }
}

// ==================== MAIN ====================
int main(int argc, char** argv) {
    // The XML file must be given on the command line: ./pa2 scene.xml
    if (argc < 2) { std::cerr << "Kullanim: " << argv[0] << " scene.xml\n"; return 1; }

    // ---------- Window and OpenGL ----------
    if (!glfwInit()) { std::cerr << "GLFW baslatilamadi\n"; return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);                  // OpenGL 3.3
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);  // modern OpenGL only, no glBegin etc.
    glfwWindowHint(GLFW_SAMPLES, 4); // MSAA: 4 samples per pixel, smooth edges
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE); // needed on macOS
#endif

    // We open the window first, because loading the scene needs OpenGL. Later we set the size from the XML.
    GLFWwindow* window = glfwCreateWindow(1280, 720, "PA2", nullptr, nullptr);
    if (!window) { std::cerr << "Pencere acilamadi\n"; glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    if (!gladLoadGL(glfwGetProcAddress)) { std::cerr << "OpenGL yuklenemedi\n"; return 1; } // load OpenGL functions
    glfwSwapInterval(1); // VSync: wait for the screen refresh

    if (!loadScene(argv[1], scene)) return 1; // read XML, models, images

    // ---------- Camera start values from the XML ----------
    const Camera& cam = scene.camera;
    glfwSetWindowSize(window, cam.width, cam.height); // imageresolution
    camPos = cam.position;
    worldUp = cam.up;
    fov = cam.fov;
    // Split the gaze into a flat part (90° to up) and an up part.
    glm::vec3 horiz = cam.gaze - glm::dot(cam.gaze, worldUp) * worldUp;
    if (glm::length(horiz) < 1e-4f) // looking straight up or down: pick any flat direction
        horiz = glm::cross(worldUp, fabs(worldUp.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0));
    baseForward = glm::normalize(horiz);
    baseRight = glm::normalize(glm::cross(baseForward, worldUp));
    yaw = 0.0f;                                                                    // we start looking at baseForward
    pitch = glm::degrees(asin(std::clamp(glm::dot(cam.gaze, worldUp), -1.0f, 1.0f))); // start up/down angle
    pitch = std::clamp(pitch, -89.0f, 89.0f);

    // ---------- Input ----------
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED); // hide the mouse, FPS style
    glfwSetCursorPosCallback(window, mouseCallback);
    glfwSetScrollCallback(window, scrollCallback);
    glfwSetWindowFocusCallback(window, focusCallback);
    glfwSetCursorEnterCallback(window, cursorEnterCallback);

    glEnable(GL_DEPTH_TEST);  // Z-buffer: near things hide far things
    glEnable(GL_MULTISAMPLE); // turn on MSAA

    unsigned int mainShader = createProgram("phong.vert", "phong.frag");    // normal drawing
    unsigned int shadowShader = createProgram("shadow.vert", "shadow.frag"); // shadow map drawing

    // ---------- Shadow map ----------
    // A shadow map is a picture that stores "how far is the closest surface from the light".
    // We make one layer for each directional light (a 2D texture array).
    unsigned int shadowFBO, shadowTex;
    glGenFramebuffers(1, &shadowFBO); // FBO = a place to draw into that is not the screen
    glGenTextures(1, &shadowTex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, shadowTex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, SHADOW_SIZE, SHADOW_SIZE, MAX_SHADOW_LIGHTS,
                 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr); // only depth, no color
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float border[] = {1, 1, 1, 1}; // outside the map = far away = no shadow
    glTexParameterfv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BORDER_COLOR, border);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO);
    glDrawBuffer(GL_NONE); // we write only depth, no color
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); // back to the screen

    // How many lights we use (not more than the shader can hold).
    int numDir = std::min((int)scene.dirLights.size(), MAX_DIR_LIGHTS);
    int numPoint = std::min((int)scene.pointLights.size(), MAX_POINT_LIGHTS);
    int numShadow = std::min(numDir, MAX_SHADOW_LIGHTS);
    if ((int)scene.dirLights.size() > MAX_DIR_LIGHTS || (int)scene.pointLights.size() > MAX_POINT_LIGHTS)
        std::cerr << "Uyari: isik sayisi siniri asildi, fazlalar yok sayiliyor\n";

    // Light space matrix = "the camera of the light". A directional light is very far away and its rays
    // are parallel, so we use an orthographic projection (no perspective). The box covers the whole world.
    std::vector<glm::mat4> lightSpace(numShadow);
    glm::vec3 center = (scene.worldMin + scene.worldMax) * 0.5f;          // middle of the world
    float radius = glm::length(scene.worldMax - scene.worldMin) * 0.5f;   // half size of the world
    for (int i = 0; i < numShadow; ++i) {
        glm::vec3 d = scene.dirLights[i].direction;
        glm::vec3 up = fabs(d.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0); // up must not be parallel to d
        glm::mat4 view = glm::lookAt(center - d * radius * 2.0f, center, up);    // put the light camera far back
        glm::mat4 proj = glm::ortho(-radius, radius, -radius, radius, 0.01f, radius * 4.0f);
        lightSpace[i] = proj * view;
    }

    // Which objects do NOT make shadows? Only the room shell: a non-collidable object with the camera inside it.
    // In a closed room the ceiling would block all the light. Everything else (rotating objects too) makes shadows.
    std::vector<bool> castsShadow(scene.instances.size(), true);
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& inst = scene.instances[i];
        bool cameraInside = glm::all(glm::greaterThanEqual(cam.position, inst.boxMin)) &&
                            glm::all(glm::lessThanEqual(cam.position, inst.boxMax));
        if (!inst.collidable && cameraInside) castsShadow[i] = false;
    }

    double lastTime = glfwGetTime(), fpsTimer = lastTime;
    int frames = 0;          // frames since the last FPS update
    float animTime = 0.0f;   // seconds since start, used for rotation

    // ==================== MAIN LOOP: runs every frame ====================
    while (!glfwWindowShouldClose(window)) {
        // ---------- Time ----------
        double now = glfwGetTime();
        float dt = float(now - lastTime); // dt = seconds since the last frame
        lastTime = now;
        animTime += dt;

        // Show FPS in the window title, 2 times per second.
        frames++;
        if (now - fpsTimer >= 0.5) {
            char title[64];
            snprintf(title, sizeof(title), "PA2 - %.0f FPS", frames / (now - fpsTimer));
            glfwSetWindowTitle(window, title);
            frames = 0; fpsTimer = now;
        }

        glfwPollEvents(); // read keyboard and mouse events

        // ---------- Model matrix of every object for this frame ----------
        std::vector<glm::mat4> models(scene.instances.size());
        for (size_t i = 0; i < scene.instances.size(); ++i) {
            Instance& inst = scene.instances[i];
            models[i] = inst.model;
            if (inst.animated) {
                // Rotate the finished object (after its scale and rotation from the XML) around the
                // world axis, at its own place (pivot): move pivot to 0, rotate, move back.
                // angle = speed * time. Rotating AFTER the scale keeps the shape solid, also when the
                // scale is not the same on all axes (for example 3 0.5 0.5).
                glm::vec3 pivot = glm::vec3(inst.model[3]); // where the object's own origin is in the world
                float angle = glm::radians(inst.animSpeed * animTime);
                models[i] = glm::translate(glm::mat4(1.0f), pivot)
                          * glm::rotate(glm::mat4(1.0f), angle, inst.animAxis)
                          * glm::translate(glm::mat4(1.0f), -pivot) * inst.model;
                // The hit box of a rotating object: we apply the SAME transform to its local box every frame.
                if (inst.collidable)
                    computeWorldBox(scene.meshes[inst.meshId], models[i], inst.boxMin, inst.boxMax);
            }
        }

        processKeyboard(window, dt); // move the camera after the boxes are updated

        // ===== PASS 1: SHADOW MAP. Draw the scene from the light, keep only depth. =====
        glUseProgram(shadowShader);
        glViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO); // draw into the shadow map, not the screen
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.0f, 4.0f); // push depth a little back, so a surface does not shadow itself ("shadow acne")
        for (int l = 0; l < numShadow; ++l) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowTex, 0, l); // layer l = light l
            glClear(GL_DEPTH_BUFFER_BIT);
            setMat4(shadowShader, "lightSpace", lightSpace[l]);
            for (size_t i = 0; i < scene.instances.size(); ++i) {
                const Instance& inst = scene.instances[i];
                if (!castsShadow[i]) continue; // the room shell does not make shadows (see above)
                const Mesh& mesh = scene.meshes[inst.meshId];
                setMat4(shadowShader, "model", models[i]);
                glBindVertexArray(mesh.vao);
                glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);
            }
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
        glBindFramebuffer(GL_FRAMEBUFFER, 0); // back to the screen

        // ===== PASS 2: draw the scene from the camera, with light, shadow and texture. =====
        int fbw, fbh;
        glfwGetFramebufferSize(window, &fbw, &fbh);                                  // window size in pixels
        if (fbw == 0 || fbh == 0) { glfwSwapBuffers(window); continue; }             // window is minimized
        glViewport(0, 0, fbw, fbh);
        glClearColor(scene.background.r, scene.background.g, scene.background.b, 1.0f); // background color (arka plan rengi)
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // View matrix = where the camera is and where it looks. Projection = perspective (far things look small).
        glm::mat4 view = glm::lookAt(camPos, camPos + cameraFront(), worldUp);
        glm::mat4 proj = glm::perspective(glm::radians(fov), float(fbw) / float(fbh), cam.nearDist, cam.farDist);

        glUseProgram(mainShader);
        setMat4(mainShader, "view", view);
        setMat4(mainShader, "projection", proj);
        setVec3(mainShader, "cameraPos", camPos);

        // ---------- Send the lights to the shader ----------
        setVec3(mainShader, "ambientLight", scene.ambientLight);
        setInt(mainShader, "numPointLights", numPoint);
        for (int i = 0; i < numPoint; ++i) {
            setVec3(mainShader, "pointPos[" + std::to_string(i) + "]", scene.pointLights[i].position);
            setVec3(mainShader, "pointIntensity[" + std::to_string(i) + "]", scene.pointLights[i].intensity);
        }
        setInt(mainShader, "numDirLights", numDir);
        setInt(mainShader, "numShadowLights", numShadow);
        for (int i = 0; i < numDir; ++i) {
            setVec3(mainShader, "dirDirection[" + std::to_string(i) + "]", scene.dirLights[i].direction);
            setVec3(mainShader, "dirIntensity[" + std::to_string(i) + "]", scene.dirLights[i].intensity);
        }
        for (int i = 0; i < numShadow; ++i)
            setMat4(mainShader, "lightSpace[" + std::to_string(i) + "]", lightSpace[i]);

        // Texture slots: 0 = texture 1, 1 = texture 2, 2 = shadow map.
        setInt(mainShader, "tex1", 0);
        setInt(mainShader, "tex2", 1);
        setInt(mainShader, "shadowMaps", 2);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, shadowTex);

        // ---------- Draw every object ----------
        for (size_t i = 0; i < scene.instances.size(); ++i) {
            const Instance& inst = scene.instances[i];
            const Mesh& mesh = scene.meshes[inst.meshId];
            // Use the material from the XML; if it does not exist, use a default one.
            Material mat = scene.materials.count(inst.materialId) ? scene.materials[inst.materialId] : Material();
            // Texture id from the XML -> OpenGL texture. 0 if it does not exist or did not load.
            auto tex = [&](int id) { return scene.textures.count(id) ? scene.textures[id] : 0u; };

            setMat4(mainShader, "model", models[i]);
            // Normal matrix = inverse transpose of the model matrix, so scaling does not break the normals.
            setMat3(mainShader, "normalMatrix", glm::transpose(glm::inverse(glm::mat3(models[i]))));

            // Material colors for Blinn-Phong
            setVec3(mainShader, "ka", mat.ambient);
            setVec3(mainShader, "kd", mat.diffuse);
            setVec3(mainShader, "ks", mat.specular);
            setFloat(mainShader, "phongExp", mat.phongExponent);

            // Choose textures: two textures > one texture > no texture.
            unsigned int t1 = 0, t2 = 0;
            float blend = 0.0f;
            if (tex(mat.texture1Id) && tex(mat.texture2Id)) {
                t1 = tex(mat.texture1Id);
                t2 = tex(mat.texture2Id);
                blend = mat.textureBlend;
            } else {
                // One texture. If only one of the two exists, use that one. We put the same texture in both slots.
                t1 = tex(mat.textureId);
                if (!t1) t1 = tex(mat.texture1Id);
                if (!t1) t1 = tex(mat.texture2Id);
                t2 = t1;
            }
            bool useTex = t1 != 0 && t2 != 0;
            setInt(mainShader, "useTexture", useTex ? 1 : 0);
            setFloat(mainShader, "textureFactor", useTex ? mat.textureFactor : 0.0f);
            setFloat(mainShader, "textureBlend", blend);
            glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, t1);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, t2);

            glBindVertexArray(mesh.vao);                       // use this model's data (bu modelin verisini kullan)
            glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);   // draw all its triangles
        }

        glfwSwapBuffers(window); // show the new picture on the screen
    }

    glfwTerminate();
    return 0;
}
