#version 330 core
// Fragment shader: runs once for every pixel.
// It finds the pixel color: Blinn-Phong lighting + shadow + texture mixing.
in vec3 worldPosition;
in vec3 worldNormal;
in vec2 uv;
out vec4 pixelColor;

const int MAX_POINT_LIGHTS = 16;       // must be the same as in main.cpp
const int MAX_DIRECTIONAL_LIGHTS = 8;
const int MAX_SHADOW_LIGHTS = 4;

uniform vec3 cameraPosition;           // where the camera is

// Lights (values are on the 0-255 scale)
uniform vec3 ambientLight;
uniform int pointLightCount;
uniform vec3 pointLightPosition[MAX_POINT_LIGHTS];
uniform vec3 pointLightIntensity[MAX_POINT_LIGHTS];
uniform int directionalLightCount;
uniform vec3 directionalLightDirection[MAX_DIRECTIONAL_LIGHTS];
uniform vec3 directionalLightIntensity[MAX_DIRECTIONAL_LIGHTS];
uniform int shadowLightCount;                     // the first shadowLightCount directional lights have shadows
uniform mat4 lightMatrix[MAX_SHADOW_LIGHTS];      // the camera of each light
uniform sampler2DArray shadowMaps;                // one shadow map layer per light

// Material
uniform vec3 materialAmbient;   // ka
uniform vec3 materialDiffuse;   // kd
uniform vec3 materialSpecular;  // ks
uniform float phongExponent;    // shine size: bigger = smaller, sharper shine

// Textures
uniform int hasTexture;         // 1 = this object has a texture
uniform sampler2D texture1;
uniform sampler2D texture2;
uniform float textureBlend;     // alpha: mix of texture 1 and texture 2
uniform float textureFactor;    // t: mix of lit color and texture

// Is this pixel in shadow for light number "light"? Returns 1 = in light, 0 = in full shadow.
// We look at 3x3 = 9 points around it and take the average (PCF), so shadow edges are soft.
float calculateShadow(int light, vec3 normal, vec3 lightDirection) {
    vec4 lightSpacePosition = lightMatrix[light] * vec4(worldPosition, 1.0); // where the light sees this pixel
    vec3 p = lightSpacePosition.xyz / lightSpacePosition.w * 0.5 + 0.5;      // [-1,1] -> [0,1]
    if (p.z > 1.0) return 1.0;                                                // outside the shadow map = in light
    float bias = max(0.003 * (1.0 - dot(normal, lightDirection)), 0.0007);   // so a surface does not shadow itself
    vec2 pixelSize = 1.0 / vec2(textureSize(shadowMaps, 0).xy);              // size of one shadow map pixel
    float litCount = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y) {
            float closestDepth = texture(shadowMaps, vec3(p.xy + vec2(x, y) * pixelSize, float(light))).r; // closest surface the light sees
            litCount += (p.z - bias > closestDepth) ? 0.0 : 1.0; // something is closer to the light = shadow
        }
    return litCount / 9.0;
}

void main() {
    vec3 normal = normalize(worldNormal);                        // surface direction
    vec3 viewDirection = normalize(cameraPosition - worldPosition); // direction to the camera
    if (dot(normal, viewDirection) < 0.0) normal = -normal;      // we see the back side: turn the normal to us

    vec3 color = materialAmbient * ambientLight; // ambient light

    // Point lights: light gets weaker with distance: irradiance = I / d^2
    for (int i = 0; i < pointLightCount; ++i) {
        vec3 toLight = pointLightPosition[i] - worldPosition;
        float distanceSquared = dot(toLight, toLight);
        vec3 lightDirection = toLight / sqrt(distanceSquared);
        vec3 irradiance = pointLightIntensity[i] / distanceSquared;
        float cosTheta = max(dot(normal, lightDirection), 0.0);  // how much the surface faces the light
        if (cosTheta > 0.0) {
            vec3 halfVector = normalize(lightDirection + viewDirection); // Blinn-Phong half vector
            vec3 diffuse = materialDiffuse * cosTheta * irradiance;
            vec3 specular = materialSpecular * pow(max(dot(normal, halfVector), 0.0), phongExponent) * irradiance;
            color += diffuse + specular;
        }
    }

    // Directional lights: no weakening with distance. Light comes from -direction. They have shadows.
    for (int i = 0; i < directionalLightCount; ++i) {
        vec3 lightDirection = normalize(-directionalLightDirection[i]);
        vec3 irradiance = directionalLightIntensity[i];
        float cosTheta = max(dot(normal, lightDirection), 0.0);
        if (cosTheta > 0.0) {
            vec3 halfVector = normalize(lightDirection + viewDirection);
            vec3 diffuse = materialDiffuse * cosTheta * irradiance;
            vec3 specular = materialSpecular * pow(max(dot(normal, halfVector), 0.0), phongExponent) * irradiance;
            float shadow = (i < shadowLightCount) ? calculateShadow(i, normal, lightDirection) : 1.0; // 0 = shadow, 1 = light
            color += shadow * (diffuse + specular);
        }
    }

    vec3 shadedColor = clamp(color / 255.0, 0.0, 1.0); // 0-255 -> 0-1, and keep it inside 0-1

    // Textures: C_texture = (1-alpha)*C1 + alpha*C2,  C_final = (1-t)*C_shaded + t*C_texture
    // mix(x, y, a) = (1-a)*x + a*y
    vec3 finalColor = shadedColor;
    if (hasTexture == 1) {
        vec3 textureColor = mix(texture(texture1, uv).rgb, texture(texture2, uv).rgb, textureBlend);
        finalColor = mix(shadedColor, textureColor, textureFactor);
    }
    pixelColor = vec4(finalColor, 1.0);
}
