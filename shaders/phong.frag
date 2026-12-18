#version 330 core
// Fragment shader: runs once for every pixel.
// It finds the pixel color: Blinn-Phong lighting + shadow + texture mixing.
in vec3 worldPos;
in vec3 normal;
in vec2 uv;
out vec4 fragColor;

const int MAX_POINT = 16;   // must be the same as in main.cpp
const int MAX_DIR = 8;
const int MAX_SHADOW = 4;

uniform vec3 cameraPos;     // where the camera is

// Lights (values are on the 0-255 scale)
uniform vec3 ambientLight;
uniform int numPointLights;
uniform vec3 pointPos[MAX_POINT];
uniform vec3 pointIntensity[MAX_POINT];
uniform int numDirLights;
uniform vec3 dirDirection[MAX_DIR];
uniform vec3 dirIntensity[MAX_DIR];
uniform int numShadowLights;          // the first numShadowLights directional lights have shadows
uniform mat4 lightSpace[MAX_SHADOW];  // the camera of each light
uniform sampler2DArray shadowMaps;    // one shadow map layer per light

// Material
uniform vec3 ka, kd, ks;    // ambient, diffuse, specular
uniform float phongExp;     // shine size: bigger = smaller, sharper shine

// Textures
uniform int useTexture;      // 1 = this object has a texture
uniform sampler2D tex1, tex2;
uniform float textureBlend;  // alpha: mix of texture 1 and texture 2
uniform float textureFactor; // t: mix of lit color and texture

// Is this pixel in shadow for light i? Returns 1 = in light, 0 = in full shadow.
// We look at 3x3 = 9 points around it and take the average (PCF), so shadow edges are soft.
float shadowFactor(int i, vec3 N, vec3 L) {
    vec4 ls = lightSpace[i] * vec4(worldPos, 1.0); // where the light sees this pixel
    vec3 p = ls.xyz / ls.w * 0.5 + 0.5;     // [-1,1] -> [0,1]
    if (p.z > 1.0) return 1.0;              // outside the shadow map = in light
    float bias = max(0.003 * (1.0 - dot(N, L)), 0.0007); // small extra distance, so a surface does not shadow itself
    vec2 texel = 1.0 / vec2(textureSize(shadowMaps, 0).xy); // size of one shadow map pixel
    float lit = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y) {
            float closest = texture(shadowMaps, vec3(p.xy + vec2(x, y) * texel, float(i))).r; // closest surface the light sees
            lit += (p.z - bias > closest) ? 0.0 : 1.0; // something is closer to the light = shadow
        }
    return lit / 9.0;
}

void main() {
    vec3 N = normalize(normal);                 // surface direction
    vec3 V = normalize(cameraPos - worldPos);   // direction to the camera
    if (dot(N, V) < 0.0) N = -N; // we see the back side: turn the normal to us (two-sided lighting)

    vec3 color = ka * ambientLight; // ambient light

    // Point lights: light gets weaker with distance: E = I / d^2
    for (int i = 0; i < numPointLights; ++i) {
        vec3 toLight = pointPos[i] - worldPos;
        float d2 = dot(toLight, toLight);
        vec3 L = toLight / sqrt(d2);      // direction to the light
        vec3 E = pointIntensity[i] / d2;
        float NdotL = max(dot(N, L), 0.0); // how much the surface faces the light
        if (NdotL > 0.0) {
            vec3 H = normalize(L + V); // Blinn-Phong half vector
            color += kd * NdotL * E + ks * pow(max(dot(N, H), 0.0), phongExp) * E; // diffuse + specular
        }
    }

    // Directional lights: no weakening with distance. Light comes from -direction. They have shadows.
    for (int i = 0; i < numDirLights; ++i) {
        vec3 L = normalize(-dirDirection[i]);
        float NdotL = max(dot(N, L), 0.0);
        if (NdotL > 0.0) {
            vec3 H = normalize(L + V);
            vec3 c = kd * NdotL * dirIntensity[i] + ks * pow(max(dot(N, H), 0.0), phongExp) * dirIntensity[i];
            float s = (i < numShadowLights) ? shadowFactor(i, N, L) : 1.0; // 0 = shadow, 1 = light
            color += s * c;
        }
    }

    vec3 shaded = clamp(color / 255.0, 0.0, 1.0); // 0-255 -> 0-1, and keep it inside 0-1

    // Textures: C_texture = (1-a)*C1 + a*C2,  C_final = (1-t)*C_shaded + t*C_texture
    // mix(x, y, a) = (1-a)*x + a*y
    vec3 finalColor = shaded;
    if (useTexture == 1) {
        vec3 texColor = mix(texture(tex1, uv).rgb, texture(tex2, uv).rgb, textureBlend);
        finalColor = mix(shaded, texColor, textureFactor);
    }
    fragColor = vec4(finalColor, 1.0);
}
