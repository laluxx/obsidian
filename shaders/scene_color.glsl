/// scene_color.glsl — how materials write light into the floating-point scene
// Radiance is stored as x / (1 + max(x)), which keeps highlights finite so that
// multisample resolve, blending and filtering behave as they do on screen.

const float SCENE_EXPOSURE = 0.6;

vec3 encodeScene(vec3 light) {
    light = max(light, vec3(0.0));
    return light / (1.0 + max(light.r, max(light.g, light.b)));
}
vec3 decodeScene(vec3 stored) {
    return stored / max(1.0 - max(stored.r, max(stored.g, stored.b)), 1e-3);
}

vec3 tonemapACES(vec3 x) {
    return (x * (2.51 * x + 0.03)) / (x * (2.51 * x + 0.59) + 0.06);
}
// Solves x = ACES(t): 2.51 (x - 1) t^2 + (0.59 x - 0.03) t + 0.06 x = 0.
vec3 inverseACES(vec3 x) {
    x      = clamp(x, 0.0, 0.9995);
    vec3 a = 2.51 * (x - 1.0);
    vec3 b = 0.59 * x - 0.03;
    vec3 c = 0.06 * x;
    return max((-b - sqrt(max(b * b - 4.0 * a * c, vec3(0.0)))) / (2.0 * a), vec3(0.0));
}
// For colours chosen as they should appear: unlit surfaces, matcaps, lines.
vec3 encodeDisplay(vec3 color) {
    return encodeScene(inverseACES(color) / SCENE_EXPOSURE);
}
