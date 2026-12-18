// scene.cpp
// This file reads the XML file, loads the .obj models and loads the texture images.

#include "scene.h"

#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>
#include <tinyxml2.h>       // XML reader library
#include "stb_image.h"      // image reader library

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;
using namespace tinyxml2;

// ==================== SMALL HELPERS ====================

// Turn a text like "1.0 2.0 3.0" into a vec3.
static glm::vec3 parseVec3(const char* text) {
    glm::vec3 v(0.0f);
    if (text) { std::istringstream ss(text); ss >> v.x >> v.y >> v.z; }
    return v;
}

// Turn a text into a number. If the text is empty or wrong, return the default value (do not crash).
static float parseFloat(const char* text, float def = 0.0f) {
    if (!text) return def;
    std::istringstream ss(text);
    float v;
    return (ss >> v) ? v : def;
}

// Remove spaces and new lines at the start and the end ("\n  models/a.obj \n" -> "models/a.obj").
static std::string trim(const char* text) {
    std::string s = text ? text : "";
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Make a vector length 1. If its length is 0, we can not do it (we would get NaN), so return the default.
static glm::vec3 safeNormalize(const glm::vec3& v, const glm::vec3& def) {
    float len = glm::length(v);
    return len > 1e-6f ? v / len : def;
}

// Get the text inside <parent><name>...</name></parent>. Returns nullptr if there is no such tag.
static const char* childText(XMLElement* parent, const char* name) {
    XMLElement* e = parent ? parent->FirstChildElement(name) : nullptr;
    return e ? e->GetText() : nullptr;
}

// ==================== OBJ LOADER ====================
// An .obj file is a text file. The lines we use:
//   v  = vertex position
//   vt = texture coordinate, UV
//   vn = normal, the direction the surface faces
//   f  = face, made of the corners above
// For every corner of every triangle we save 8 numbers: [x y z  nx ny nz  u v].
static bool loadObj(const std::string& path, Mesh& mesh) {
    std::ifstream file(path);
    if (!file) { std::cerr << "OBJ acilamadi: " << path << "\n"; return false; }

    std::vector<glm::vec3> positions, normals;
    std::vector<glm::vec2> uvs;
    std::vector<float> data;               // the final list we send to the GPU
    glm::vec3 mn(1e30f), mx(-1e30f);       // smallest and biggest x, y, z = the model's box

    // One corner of a face can be written as "v/vt/vn", "v//vn", "v/vt" or "v". Read the numbers.
    struct Corner { int v = 0, t = 0, n = 0; };
    auto parseCorner = [](const std::string& s) {
        Corner c;
        size_t a = s.find('/');
        c.v = std::stoi(s.substr(0, a));
        if (a != std::string::npos) {
            size_t b = s.find('/', a + 1);
            std::string t = s.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
            if (!t.empty()) c.t = std::stoi(t);
            if (b != std::string::npos && b + 1 < s.size()) c.n = std::stoi(s.substr(b + 1));
        }
        return c;
    };
    // OBJ numbers start from 1, C++ starts from 0. A negative number counts from the end.
    auto fix = [](int i, size_t size) { return i > 0 ? i - 1 : (int)size + i; };
    auto valid = [](int i, size_t size) { return i >= 0 && i < (int)size; }; // is the number inside the list?

    std::string line;
    while (std::getline(file, line)) {
        std::istringstream ss(line);
        std::string type;
        ss >> type;   // first word of the line
        if (type == "v")       { glm::vec3 p; ss >> p.x >> p.y >> p.z; positions.push_back(p); }
        else if (type == "vt") { glm::vec2 t; ss >> t.x >> t.y; uvs.push_back(t); }
        else if (type == "vn") { glm::vec3 n; ss >> n.x >> n.y >> n.z; normals.push_back(n); }
        else if (type == "f") {
            std::vector<Corner> corners;
            std::string tok;
            while (ss >> tok) corners.push_back(parseCorner(tok));
            // OpenGL draws triangles. A face with more corners is cut like a fan: (0,1,2), (0,2,3), ...
            for (size_t k = 1; k + 1 < corners.size(); ++k) {
                Corner tri[3] = {corners[0], corners[k], corners[k + 1]};
                glm::vec3 p[3];
                bool ok = true;
                for (int j = 0; j < 3; ++j) {
                    int vi = fix(tri[j].v, positions.size());
                    if (!valid(vi, positions.size())) { ok = false; break; }
                    p[j] = positions[vi];
                }
                if (!ok) continue; // a broken face, skip it
                // If the file has no normal, calculate the face normal with a cross product.
                glm::vec3 faceN = safeNormalize(glm::cross(p[1] - p[0], p[2] - p[0]), glm::vec3(0, 1, 0));
                for (int j = 0; j < 3; ++j) {
                    int ni = fix(tri[j].n, normals.size()), ti = fix(tri[j].t, uvs.size());
                    glm::vec3 n = (tri[j].n && valid(ni, normals.size())) ? normals[ni] : faceN;
                    glm::vec2 uv = (tri[j].t && valid(ti, uvs.size())) ? uvs[ti] : glm::vec2(0.0f); // no UV -> (0,0)
                    data.insert(data.end(), {p[j].x, p[j].y, p[j].z, n.x, n.y, n.z, uv.x, uv.y});
                    mn = glm::min(mn, p[j]);   // update the box
                    mx = glm::max(mx, p[j]);
                }
            }
        }
    }
    if (data.empty()) { std::cerr << "OBJ bos: " << path << "\n"; return false; }

    mesh.vertexCount = (int)data.size() / 8; // 8 numbers per corner
    mesh.localMin = mn;
    mesh.localMax = mx;

    // Send the data to the GPU
    // VBO = the data itself. VAO = the description: "which numbers are position, normal, UV".
    glGenVertexArrays(1, &mesh.vao);
    glGenBuffers(1, &mesh.vbo);
    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, data.size() * sizeof(float), data.data(), GL_STATIC_DRAW);
    GLsizei stride = 8 * sizeof(float); // jump 8 numbers to reach the next corner
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);                   // location 0 = position, numbers 0-2
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float))); // location 1 = normal, numbers 3-5
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float))); // location 2 = UV, numbers 6-7
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
    return true;
}

// ==================== TEXTURE LOADER ====================
static unsigned int loadTexture(const std::string& path) {
    // In OpenGL, UV (0,0) is the BOTTOM-left corner. In image files it is the TOP-left. So we flip the image.
    stbi_set_flip_vertically_on_load(true);
    int w, h, ch;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &ch, 4); // 4 = always read as RGBA
    if (!pixels) { std::cerr << "Doku yuklenemedi: " << path << "\n"; return 0; }

    unsigned int tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels); // send the image to the GPU
    glGenerateMipmap(GL_TEXTURE_2D); // small copies of the image for far away surfaces
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);   // if UV > 1, repeat the image
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); // smooth when far
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);               // smooth when near
    stbi_image_free(pixels); // the GPU has a copy now, free the memory
    return tex;
}

// ==================== HIT BOX ====================
// Take the 8 corners of the model's own box, move them with the matrix into the world,
// then take the smallest and biggest x, y, z. The result is a box that stands straight in the world (AABB).
void computeWorldBox(const Mesh& mesh, const glm::mat4& model, glm::vec3& outMin, glm::vec3& outMax) {
    outMin = glm::vec3(1e30f);
    outMax = glm::vec3(-1e30f);
    for (int i = 0; i < 8; ++i) {
        // i goes 0..7. Its 3 bits choose min or max for x, y and z -> all 8 corners.
        glm::vec3 corner((i & 1) ? mesh.localMax.x : mesh.localMin.x,
                         (i & 2) ? mesh.localMax.y : mesh.localMin.y,
                         (i & 4) ? mesh.localMax.z : mesh.localMin.z);
        glm::vec3 w = glm::vec3(model * glm::vec4(corner, 1.0f)); // corner in the world
        outMin = glm::min(outMin, w);
        outMax = glm::max(outMax, w);
    }
}

// Hit box of a ROTATING object: the box covers every place the object can turn to.
// The object turns around "axis" through "pivot" (see main.cpp). Each of the 8 corners then moves on a circle:
//   center c = the point on the axis next to the corner, radius r = distance from the corner to c.
// The box of a circle has half size r * sqrt(1 - axis_i^2) on world axis i
// (0 on the rotation axis itself, r on the axes that are 90 degrees to it).
// We compute this box only once, so the object can never turn into the camera.
void computeSweptBox(const Mesh& mesh, const glm::mat4& model, const glm::vec3& axis,
                     glm::vec3& outMin, glm::vec3& outMax) {
    glm::vec3 pivot = glm::vec3(model[3]); // the same pivot as the animation in main.cpp
    outMin = glm::vec3(1e30f);
    outMax = glm::vec3(-1e30f);
    for (int i = 0; i < 8; ++i) {
        glm::vec3 corner((i & 1) ? mesh.localMax.x : mesh.localMin.x,
                         (i & 2) ? mesh.localMax.y : mesh.localMin.y,
                         (i & 4) ? mesh.localMax.z : mesh.localMin.z);
        glm::vec3 w = glm::vec3(model * glm::vec4(corner, 1.0f));      // corner in the world
        glm::vec3 c = pivot + axis * glm::dot(w - pivot, axis);       // center of its circle
        float r = glm::length(w - c);                                  // radius of its circle
        glm::vec3 half = r * glm::sqrt(glm::max(glm::vec3(1.0f) - axis * axis, glm::vec3(0.0f)));
        outMin = glm::min(outMin, c - half);
        outMax = glm::max(outMax, c + half);
    }
}

// ==================== LOAD THE SCENE ====================
bool loadScene(const std::string& xmlPath, Scene& scene) {
    XMLDocument doc;
    if (doc.LoadFile(xmlPath.c_str()) != XML_SUCCESS) {
        std::cerr << "XML okunamadi: " << xmlPath << "\n";
        return false;
    }
    XMLElement* root = doc.FirstChildElement("scene");
    if (!root) { std::cerr << "<scene> etiketi yok\n"; return false; }

    // File paths in the XML are relative to the XML's own folder.
    fs::path baseDir = fs::absolute(xmlPath).parent_path();

    // ---------- Background and world bounds ----------
    if (const char* t = childText(root, "background")) scene.background = parseVec3(t) / 255.0f; // 0-255 -> 0-1
    if (XMLElement* wb = root->FirstChildElement("worldbounds")) {
        scene.worldMin = parseVec3(childText(wb, "min"));
        scene.worldMax = parseVec3(childText(wb, "max"));
    }

    // ---------- Camera ----------
    if (XMLElement* c = root->FirstChildElement("camera")) {
        Camera& cam = scene.camera;
        if (const char* t = childText(c, "position")) cam.position = parseVec3(t);
        if (const char* t = childText(c, "gaze")) cam.gaze = safeNormalize(parseVec3(t), glm::vec3(0, 0, -1));
        if (const char* t = childText(c, "up")) cam.up = safeNormalize(parseVec3(t), glm::vec3(0, 1, 0));
        cam.fov = parseFloat(childText(c, "fov"), cam.fov);
        cam.nearDist = parseFloat(childText(c, "neardistance"), cam.nearDist);
        cam.farDist = parseFloat(childText(c, "fardistance"), cam.farDist);
        if (const char* t = childText(c, "imageresolution")) {
            std::istringstream ss(t); ss >> cam.width >> cam.height;
        }
    }

    // ---------- Lights ----------
    if (XMLElement* lights = root->FirstChildElement("lights")) {
        if (const char* t = childText(lights, "ambientlight")) scene.ambientLight = parseVec3(t);
        for (XMLElement* e = lights->FirstChildElement("pointlight"); e; e = e->NextSiblingElement("pointlight"))
            scene.pointLights.push_back({parseVec3(childText(e, "position")), parseVec3(childText(e, "intensity"))});
        for (XMLElement* e = lights->FirstChildElement("directionallight"); e; e = e->NextSiblingElement("directionallight"))
            scene.dirLights.push_back({safeNormalize(parseVec3(childText(e, "direction")), glm::vec3(0, -1, 0)), parseVec3(childText(e, "intensity"))});
    }

    // ---------- Textures ----------
    if (XMLElement* texs = root->FirstChildElement("textures"))
        for (XMLElement* e = texs->FirstChildElement("texture"); e; e = e->NextSiblingElement("texture"))
            if (!trim(e->GetText()).empty()) {
                unsigned int t = loadTexture((baseDir / trim(e->GetText())).string());
                if (t) scene.textures[e->IntAttribute("id")] = t; // if it did not load, the material is drawn without it
            }

    // ---------- Materials ----------
    if (XMLElement* mats = root->FirstChildElement("materials"))
        for (XMLElement* e = mats->FirstChildElement("material"); e; e = e->NextSiblingElement("material")) {
            Material m;
            if (const char* t = childText(e, "ambient")) m.ambient = parseVec3(t);
            if (const char* t = childText(e, "diffuse")) m.diffuse = parseVec3(t);
            if (const char* t = childText(e, "specular")) m.specular = parseVec3(t);
            m.phongExponent = parseFloat(childText(e, "phongexponent"), 1.0f);
            if (const char* t = childText(e, "mirrorreflectance")) m.mirror = parseVec3(t);
            m.textureFactor = parseFloat(childText(e, "texturefactor"), 0.0f);
            m.textureId = (int)parseFloat(childText(e, "textureid"), 0);   // 0 = no texture
            m.texture1Id = (int)parseFloat(childText(e, "texture1id"), 0);
            m.texture2Id = (int)parseFloat(childText(e, "texture2id"), 0);
            m.textureBlend = parseFloat(childText(e, "textureblend"), 0.0f);
            scene.materials[e->IntAttribute("id")] = m;
        }

    // ---------- Transformations ----------
    // We save each one with a name like "t1", "s2", "r1", so the instances can find them.
    std::map<std::string, glm::mat4> transforms;
    if (XMLElement* tr = root->FirstChildElement("transformations")) {
        for (XMLElement* e = tr->FirstChildElement(); e; e = e->NextSiblingElement()) {
            std::string name = e->Name();
            std::string id = std::to_string(e->IntAttribute("id"));
            std::istringstream ss(e->GetText() ? e->GetText() : "");
            if (name == "translation") {        // move
                glm::vec3 t; ss >> t.x >> t.y >> t.z;
                transforms["t" + id] = glm::translate(glm::mat4(1.0f), t);
            } else if (name == "scaling") {     // make bigger/smaller
                glm::vec3 s; ss >> s.x >> s.y >> s.z;
                transforms["s" + id] = glm::scale(glm::mat4(1.0f), s);
            } else if (name == "rotation") {    // turn: angle in degrees + axis
                float angle; glm::vec3 axis; ss >> angle >> axis.x >> axis.y >> axis.z;
                transforms["r" + id] = glm::rotate(glm::mat4(1.0f), glm::radians(angle), safeNormalize(axis, glm::vec3(0, 1, 0)));
            }
        }
    }

    // ---------- Objects: first meshes, then instances ----------
    XMLElement* objects = root->FirstChildElement("objects");
    if (!objects) { std::cerr << "<objects> yok\n"; return false; }

    // A mesh = one .obj file, loaded only once.
    for (XMLElement* e = objects->FirstChildElement("mesh"); e; e = e->NextSiblingElement("mesh")) {
        Mesh mesh;
        mesh.materialId = (int)parseFloat(childText(e, "materialid"), 0);
        std::string file = trim(childText(e, "objfile"));
        // If the file can not be loaded, skip this mesh, but still open the rest of the scene.
        if (file.empty() || !loadObj((baseDir / file).string(), mesh)) { std::cerr << "Mesh atlandi: id " << e->IntAttribute("id") << "\n"; continue; }
        scene.meshes[e->IntAttribute("id")] = mesh;
    }

    // An instance = one copy of a mesh in the scene, with its own place, size and turn.
    for (XMLElement* e = objects->FirstChildElement("instance"); e; e = e->NextSiblingElement("instance")) {
        Instance inst;
        inst.meshId = (int)parseFloat(childText(e, "basemeshid"), 0);
        if (!scene.meshes.count(inst.meshId)) { std::cerr << "Instance atlandi, bilinmeyen mesh: " << inst.meshId << "\n"; continue; }
        const Mesh& mesh = scene.meshes[inst.meshId];
        // If the instance has no material, use the mesh's material.
        inst.materialId = (int)parseFloat(childText(e, "materialid"), (float)mesh.materialId);

        // "t1 r1 s1" -> M = T1 * R1 * S1. We multiply left to right. On a point this works right to left:
        // first scale, then rotate, then move.
        if (const char* t = childText(e, "transformations")) {
            std::istringstream ss(t);
            std::string tok;
            while (ss >> tok) {
                if (transforms.count(tok)) inst.model = inst.model * transforms[tok];
                else std::cerr << "Bilinmeyen donusum: " << tok << "\n";
            }
        }

        // collidable: default is true. "false", "False", "FALSE" and "0" mean false.
        if (const char* t = childText(e, "collidable")) {
            std::string v = trim(t);
            for (char& ch : v) ch = (char)tolower(ch);   // make it lowercase
            inst.collidable = !(v == "false" || v == "0");
        }

        // animation: keep turning around "axis" at "speed" degrees per second.
        if (XMLElement* a = e->FirstChildElement("animation")) {
            inst.animated = true;
            inst.animAxis = safeNormalize(parseVec3(childText(a, "axis")), glm::vec3(0, 1, 0));
            inst.animSpeed = parseFloat(childText(a, "speed"), 0.0f);
        }

        // Hit box, computed once with the start matrix. A rotating object gets a bigger box
        // that covers its whole turn, so it can not turn into the camera.
        if (inst.animated) computeSweptBox(mesh, inst.model, inst.animAxis, inst.boxMin, inst.boxMax);
        else               computeWorldBox(mesh, inst.model, inst.boxMin, inst.boxMax);
        scene.instances.push_back(inst);
    }

    std::cout << "Sahne yuklendi: " << scene.meshes.size() << " mesh, "
              << scene.instances.size() << " instance, "
              << scene.pointLights.size() + scene.dirLights.size() << " isik" << std::endl;
    return true;
}
