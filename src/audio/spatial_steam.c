/// spatial_steam — Steam Audio backend for spatial.c, loaded at run time
#include "spatial_steam.h"
#include "audio.h"
#include "steam-audio/include/phonon.h"
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Second order: a wall to the left is heard on the left, not merely wide. */
#define AMBISONIC_ORDER 2
#define AMBISONIC_CHANNELS 9
#define REVERB_SECONDS 2.2f
#define RAYS 8192
#define BOUNCES 48

/// Library

#define STEAM_FUNCTIONS(X)                                                     \
    X(ContextCreate) X(ContextRelease) X(HRTFCreate) X(HRTFRelease)            \
    X(BinauralEffectCreate) X(BinauralEffectRelease) X(BinauralEffectApply)    \
    X(BinauralEffectReset) X(DirectEffectCreate) X(DirectEffectRelease)        \
    X(DirectEffectApply) X(DirectEffectReset) X(ReflectionEffectCreate)        \
    X(ReflectionEffectRelease) X(ReflectionEffectApply)                        \
    X(ReflectionEffectReset) X(AmbisonicsDecodeEffectReset)                    \
    X(AmbisonicsDecodeEffectCreate) X(AmbisonicsDecodeEffectRelease)           \
    X(AmbisonicsDecodeEffectApply) X(SceneCreate) X(SceneRelease)              \
    X(SceneCommit) X(StaticMeshCreate) X(StaticMeshRelease) X(StaticMeshAdd)   \
    X(SimulatorCreate) X(SimulatorRelease) X(SimulatorSetScene)                \
    X(SimulatorCommit) X(SimulatorSetSharedInputs) X(SimulatorRunDirect)       \
    X(SimulatorRunReflections) X(SourceCreate) X(SourceRelease) X(SourceAdd)   \
    X(SourceSetInputs) X(SourceGetOutputs)

static struct {
#define X(name) __typeof__(&ipl##name) name;
    STEAM_FUNCTIONS(X)
#undef X
} ipl;
static void *s_library;

static bool load_library(void) {
    if (s_library) return true;
    const char *paths[] = {getenv("OBSIDIAN_STEAM_AUDIO"),
                           "./vendor/steam-audio/lib/linux-x64/libphonon.so",
                           "libphonon.so"};
    for (int i = 0; i < 3 && !s_library; ++i)
        if (paths[i] && *paths[i]) s_library = dlopen(paths[i], RTLD_NOW | RTLD_LOCAL);
    if (!s_library) return false;
#define X(name)                                                                \
    ipl.name = (__typeof__(&ipl##name))dlsym(s_library, "ipl" #name);          \
    if (!ipl.name) {                                                           \
        fprintf(stderr, "[Audio] libphonon lacks ipl" #name "\n");             \
        dlclose(s_library);                                                    \
        s_library = NULL;                                                      \
        return false;                                                          \
    }
    STEAM_FUNCTIONS(X)
#undef X
    return true;
}

/// State

static IPLContext s_context;
static IPLHRTF s_hrtf;
static IPLScene s_scene;
static IPLStaticMesh s_mesh;
static IPLSimulator s_simulator;
static IPLSource s_sources[OBS_SPATIAL_VOICES], s_room;
static IPLDirectEffect s_direct[OBS_SPATIAL_VOICES];
static IPLBinauralEffect s_binaural[OBS_SPATIAL_VOICES];
static IPLReflectionEffect s_reflection;
static IPLAmbisonicsDecodeEffect s_decode;
static IPLDirectEffectParams s_simulated[OBS_SPATIAL_VOICES];
static IPLDirectEffectParams s_heard[OBS_SPATIAL_VOICES];
static float s_ambisonic[AMBISONIC_CHANNELS][OBS_SPATIAL_BLOCK];
static float s_ears[2][OBS_SPATIAL_BLOCK], s_filtered[OBS_SPATIAL_BLOCK];
static int s_ir_frames;

/* The worker owns reflection tracing; everything here is under its mutex. */
static pthread_t s_worker;
static pthread_mutex_t s_wake_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_wake = PTHREAD_COND_INITIALIZER;
static bool s_worker_runs, s_quit, s_requested, s_busy;
static IPLCoordinateSpace3 s_request;
static float s_traced_from[3];
static bool s_room_ready; /* atomic */

static IPLVector3 vec(const float v[3]) { return (IPLVector3){v[0], v[1], v[2]}; }

static IPLCoordinateSpace3 space(const ObsListener *ears) {
    const float *f = ears->forward, *u = ears->up;
    return (IPLCoordinateSpace3){
        .right = {f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2],
                  f[0] * u[1] - f[1] * u[0]},
        .up = vec(u),
        .ahead = vec(f),
        .origin = vec(ears->position)};
}

/// Room tracing

static void trace_room(IPLCoordinateSpace3 listener) {
    IPLSimulationInputs in = {.flags = IPL_SIMULATIONFLAGS_REFLECTIONS,
                              .source = listener,
                              .reverbScale = {1.0f, 1.0f, 1.0f}};
    IPLSimulationSharedInputs shared = {.listener = listener,
                                        .numRays = RAYS,
                                        .numBounces = BOUNCES,
                                        .duration = REVERB_SECONDS,
                                        .order = AMBISONIC_ORDER,
                                        .irradianceMinDistance = 1.0f};
    ipl.SourceSetInputs(s_room, IPL_SIMULATIONFLAGS_REFLECTIONS, &in);
    ipl.SimulatorSetSharedInputs(s_simulator, IPL_SIMULATIONFLAGS_REFLECTIONS,
                                 &shared);
    ipl.SimulatorRunReflections(s_simulator);
    __atomic_store_n(&s_room_ready, true, __ATOMIC_RELEASE);
}

static void *worker(void *unused) {
    (void)unused;
    pthread_mutex_lock(&s_wake_lock);
    while (!s_quit) {
        if (!s_requested) {
            pthread_cond_wait(&s_wake, &s_wake_lock);
            continue;
        }
        const IPLCoordinateSpace3 listener = s_request;
        s_requested = false;
        s_busy = true;
        pthread_mutex_unlock(&s_wake_lock);
        trace_room(listener);
        pthread_mutex_lock(&s_wake_lock);
        s_busy = false;
    }
    pthread_mutex_unlock(&s_wake_lock);
    return NULL;
}

/// Lifecycle

bool obs_steam_open(void) {
    if (s_context) return true;
    if (!load_library()) return false;
    IPLContextSettings context = {.version = STEAMAUDIO_VERSION,
                                  .simdLevel = IPL_SIMDLEVEL_AVX2};
    IPLAudioSettings audio = {AUDIO_SAMPLE_RATE, OBS_SPATIAL_BLOCK};
    IPLHRTFSettings hrtf = {.type = IPL_HRTFTYPE_DEFAULT, .volume = 1.0f,
                                .normType = IPL_HRTFNORMTYPE_RMS};
    s_ir_frames = (int)(REVERB_SECONDS * AUDIO_SAMPLE_RATE);
    bool ok = ipl.ContextCreate(&context, &s_context) == IPL_STATUS_SUCCESS &&
              ipl.HRTFCreate(s_context, &audio, &hrtf, &s_hrtf) ==
                  IPL_STATUS_SUCCESS;
    IPLDirectEffectSettings direct = {.numChannels = 1};
    IPLBinauralEffectSettings binaural = {.hrtf = s_hrtf};
    for (int i = 0; ok && i < OBS_SPATIAL_VOICES; ++i)
        ok = ipl.DirectEffectCreate(s_context, &audio, &direct, &s_direct[i]) ==
                 IPL_STATUS_SUCCESS &&
             ipl.BinauralEffectCreate(s_context, &audio, &binaural,
                                      &s_binaural[i]) == IPL_STATUS_SUCCESS;
    IPLReflectionEffectSettings reflection = {
        .type = IPL_REFLECTIONEFFECTTYPE_CONVOLUTION,
        .irSize = s_ir_frames,
        .numChannels = AMBISONIC_CHANNELS};
    IPLAmbisonicsDecodeEffectSettings decode = {
        .speakerLayout = {.type = IPL_SPEAKERLAYOUTTYPE_STEREO},
        .hrtf = s_hrtf,
        .maxOrder = AMBISONIC_ORDER};
    ok = ok &&
         ipl.ReflectionEffectCreate(s_context, &audio, &reflection,
                                    &s_reflection) == IPL_STATUS_SUCCESS &&
         ipl.AmbisonicsDecodeEffectCreate(s_context, &audio, &decode,
                                          &s_decode) == IPL_STATUS_SUCCESS;
    if (!ok) {
        fprintf(stderr, "[Audio] Steam Audio did not start\n");
        obs_steam_close();
    }
    return ok;
}

static void close_world(void) {
    if (s_worker_runs) {
        pthread_mutex_lock(&s_wake_lock);
        s_quit = true;
        pthread_cond_signal(&s_wake);
        pthread_mutex_unlock(&s_wake_lock);
        pthread_join(s_worker, NULL);
        s_worker_runs = s_quit = s_requested = s_busy = false;
    }
    __atomic_store_n(&s_room_ready, false, __ATOMIC_RELEASE);
    for (int i = 0; i < OBS_SPATIAL_VOICES; ++i)
        if (s_sources[i]) ipl.SourceRelease(&s_sources[i]);
    if (s_room) ipl.SourceRelease(&s_room);
    if (s_simulator) ipl.SimulatorRelease(&s_simulator);
    if (s_mesh) ipl.StaticMeshRelease(&s_mesh);
    if (s_scene) ipl.SceneRelease(&s_scene);
}

void obs_steam_close(void) {
    if (!s_context) return;
    close_world();
    for (int i = 0; i < OBS_SPATIAL_VOICES; ++i) {
        if (s_direct[i]) ipl.DirectEffectRelease(&s_direct[i]);
        if (s_binaural[i]) ipl.BinauralEffectRelease(&s_binaural[i]);
    }
    if (s_reflection) ipl.ReflectionEffectRelease(&s_reflection);
    if (s_decode) ipl.AmbisonicsDecodeEffectRelease(&s_decode);
    if (s_hrtf) ipl.HRTFRelease(&s_hrtf);
    ipl.ContextRelease(&s_context);
    s_context = NULL;
}

/// World

static const IPLMaterial MATERIALS[OBS_SURFACE_COUNT] = {
    [OBS_SURFACE_STONE] = {{.06f, .08f, .11f}, .25f, {.006f, .002f, .001f}},
    [OBS_SURFACE_WOOD] = {{.12f, .08f, .08f}, .20f, {.060f, .015f, .008f}},
    [OBS_SURFACE_GRASS] = {{.20f, .60f, .80f}, .60f, {.001f, .001f, .001f}},
    [OBS_SURFACE_METAL] = {{.10f, .06f, .05f}, .10f, {.060f, .020f, .010f}},
    [OBS_SURFACE_GLASS] = {{.06f, .03f, .02f}, .05f, {.080f, .030f, .012f}},
    [OBS_SURFACE_CARPET] = {{.15f, .45f, .65f}, .40f, {.020f, .005f, .003f}},
    [OBS_SURFACE_GRAVEL] = {{.25f, .55f, .70f}, .70f, {.001f, .001f, .001f}},
    [OBS_SURFACE_WATER] = {{.01f, .02f, .03f}, .10f, {.010f, .004f, .002f}},
};

bool obs_steam_set_world(const ObsAcousticBox *boxes, uint32_t count) {
    close_world();
    if (!count) return true;
    IPLVector3 *points = malloc(count * 8u * sizeof(*points));
    IPLTriangle *faces = malloc(count * 12u * sizeof(*faces));
    IPLint32 *kinds = malloc(count * 12u * sizeof(*kinds));
    bool ok = points && faces && kinds;
    static const int side[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6},
                                    {0, 1, 4}, {1, 5, 4}, {2, 6, 3}, {3, 6, 7},
                                    {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    for (uint32_t b = 0; ok && b < count; ++b) {
        for (int i = 0; i < 8; ++i)
            points[b * 8 + (uint32_t)i] =
                (IPLVector3){i & 1 ? boxes[b].max[0] : boxes[b].min[0],
                             i & 2 ? boxes[b].max[1] : boxes[b].min[1],
                             i & 4 ? boxes[b].max[2] : boxes[b].min[2]};
        for (int t = 0; t < 12; ++t) {
            for (int k = 0; k < 3; ++k)
                faces[b * 12 + (uint32_t)t].indices[k] = (int)b * 8 + side[t][k];
            kinds[b * 12 + (uint32_t)t] = (IPLint32)boxes[b].surface;
        }
    }
    IPLSceneSettings scene = {.type = IPL_SCENETYPE_DEFAULT};
    IPLStaticMeshSettings mesh = {.numVertices = (int)count * 8,
                                  .numTriangles = (int)count * 12,
                                  .numMaterials = OBS_SURFACE_COUNT,
                                  .vertices = points,
                                  .triangles = faces,
                                  .materialIndices = kinds,
                                  .materials = (IPLMaterial *)MATERIALS};
    ok = ok && ipl.SceneCreate(s_context, &scene, &s_scene) == IPL_STATUS_SUCCESS &&
         ipl.StaticMeshCreate(s_scene, &mesh, &s_mesh) == IPL_STATUS_SUCCESS;
    free(points);
    free(faces);
    free(kinds);
    IPLSimulationSettings simulation = {
        .flags = IPL_SIMULATIONFLAGS_DIRECT | IPL_SIMULATIONFLAGS_REFLECTIONS,
        .sceneType = IPL_SCENETYPE_DEFAULT,
        .reflectionType = IPL_REFLECTIONEFFECTTYPE_CONVOLUTION,
        .maxNumOcclusionSamples = 32,
        .maxNumRays = RAYS,
        .numDiffuseSamples = 1024,
        .maxDuration = REVERB_SECONDS,
        .maxOrder = AMBISONIC_ORDER,
        .maxNumSources = OBS_SPATIAL_VOICES + 1,
        .numThreads = 2,
        .samplingRate = AUDIO_SAMPLE_RATE,
        .frameSize = OBS_SPATIAL_BLOCK};
    if (ok) {
        ipl.StaticMeshAdd(s_mesh, s_scene);
        ipl.SceneCommit(s_scene);
        ok = ipl.SimulatorCreate(s_context, &simulation, &s_simulator) ==
             IPL_STATUS_SUCCESS;
    }
    if (ok) ipl.SimulatorSetScene(s_simulator, s_scene);
    /* Every source exists up front, so nothing is committed while tracing. */
    IPLSourceSettings heard = {.flags = IPL_SIMULATIONFLAGS_DIRECT};
    IPLSourceSettings room = {.flags = IPL_SIMULATIONFLAGS_REFLECTIONS};
    for (int i = 0; ok && i < OBS_SPATIAL_VOICES; ++i) {
        ok = ipl.SourceCreate(s_simulator, &heard, &s_sources[i]) ==
             IPL_STATUS_SUCCESS;
        if (ok) ipl.SourceAdd(s_sources[i], s_simulator);
    }
    ok = ok && ipl.SourceCreate(s_simulator, &room, &s_room) == IPL_STATUS_SUCCESS;
    if (ok) {
        ipl.SourceAdd(s_room, s_simulator);
        ipl.SimulatorCommit(s_simulator);
        s_traced_from[0] = INFINITY;
        s_worker_runs = pthread_create(&s_worker, NULL, worker, NULL) == 0;
        ok = s_worker_runs;
    }
    if (!ok) close_world();
    return ok;
}

/// Simulation

void obs_steam_simulate(const ObsListener *ears,
                        const ObsSteamVoice voices[OBS_SPATIAL_VOICES]) {
    const IPLCoordinateSpace3 listener = space(ears);
    for (int i = 0; i < OBS_SPATIAL_VOICES; ++i)
        s_simulated[i] = (IPLDirectEffectParams){
            .flags = IPL_DIRECTEFFECTFLAGS_APPLYDISTANCEATTENUATION,
            .distanceAttenuation = voices[i].distance_gain,
            .occlusion = 1.0f};
    if (!s_simulator) return;

    const IPLSimulationFlags direct = IPL_SIMULATIONFLAGS_DIRECT;
    for (int i = 0; i < OBS_SPATIAL_VOICES; ++i) {
        IPLSimulationInputs in = {
            .flags = voices[i].active ? direct : (IPLSimulationFlags)0,
            .directFlags = IPL_DIRECTSIMULATIONFLAGS_AIRABSORPTION |
                           IPL_DIRECTSIMULATIONFLAGS_OCCLUSION |
                           IPL_DIRECTSIMULATIONFLAGS_TRANSMISSION,
            .source = {.right = {1, 0, 0}, .up = {0, 1, 0}, .ahead = {0, 0, -1},
                       .origin = vec(voices[i].position)},
            .occlusionType = IPL_OCCLUSIONTYPE_VOLUMETRIC,
            .occlusionRadius = 0.5f,
            .numOcclusionSamples = 24,
            .numTransmissionRays = 4};
        ipl.SourceSetInputs(s_sources[i], direct, &in);
    }
    IPLSimulationSharedInputs shared = {.listener = listener};
    ipl.SimulatorSetSharedInputs(s_simulator, direct, &shared);
    ipl.SimulatorRunDirect(s_simulator);
    for (int i = 0; i < OBS_SPATIAL_VOICES; ++i) {
        if (!voices[i].active) continue;
        IPLSimulationOutputs out = {0};
        ipl.SourceGetOutputs(s_sources[i], direct, &out);
        out.direct.flags = IPL_DIRECTEFFECTFLAGS_APPLYDISTANCEATTENUATION |
                           IPL_DIRECTEFFECTFLAGS_APPLYAIRABSORPTION |
                           IPL_DIRECTEFFECTFLAGS_APPLYOCCLUSION |
                           IPL_DIRECTEFFECTFLAGS_APPLYTRANSMISSION;
        out.direct.transmissionType = IPL_TRANSMISSIONTYPE_FREQDEPENDENT;
        out.direct.distanceAttenuation = voices[i].distance_gain;
        s_simulated[i] = out.direct;
    }

    const float moved = hypotf(hypotf(ears->position[0] - s_traced_from[0],
                                      ears->position[1] - s_traced_from[1]),
                               ears->position[2] - s_traced_from[2]);
    pthread_mutex_lock(&s_wake_lock);
    if (!s_busy && !s_requested && !(moved < 0.35f)) {
        s_request = listener;
        s_requested = true;
        memcpy(s_traced_from, ears->position, sizeof(s_traced_from));
        pthread_cond_signal(&s_wake);
    }
    pthread_mutex_unlock(&s_wake_lock);
}

/// Mixing

void obs_steam_publish(void) { memcpy(s_heard, s_simulated, sizeof(s_heard)); }

void obs_steam_voice_reset(uint32_t voice) {
    ipl.DirectEffectReset(s_direct[voice]);
    ipl.BinauralEffectReset(s_binaural[voice]);
}

void obs_steam_room_reset(void) {
    ipl.ReflectionEffectReset(s_reflection);
    ipl.AmbisonicsDecodeEffectReset(s_decode);
}

void obs_steam_voice_apply(uint32_t voice, const float *mono,
                           const float direction[3], float placed, float *left,
                           float *right, float *openness) {
    IPLDirectEffectParams direct = s_heard[voice];
    float *source[1] = {(float *)mono}, *filtered[1] = {s_filtered};
    float *ears[2] = {s_ears[0], s_ears[1]};
    IPLAudioBuffer in = {1, OBS_SPATIAL_BLOCK, source};
    IPLAudioBuffer mid = {1, OBS_SPATIAL_BLOCK, filtered};
    IPLAudioBuffer out = {2, OBS_SPATIAL_BLOCK, ears};
    ipl.DirectEffectApply(s_direct[voice], &direct, &in, &mid);
    IPLBinauralEffectParams params = {
        .direction = vec(direction),
        .interpolation = IPL_HRTFINTERPOLATION_BILINEAR,
        .spatialBlend = placed,
        .hrtf = s_hrtf};
    ipl.BinauralEffectApply(s_binaural[voice], &params, &mid, &out);
    for (int i = 0; i < OBS_SPATIAL_BLOCK; ++i) {
        left[i] += s_ears[0][i];
        right[i] += s_ears[1][i];
    }
    /* How much of the source shares this room, for its reverb send. */
    *openness = direct.flags & IPL_DIRECTEFFECTFLAGS_APPLYOCCLUSION
                    ? direct.occlusion + (1.0f - direct.occlusion) * 0.25f
                    : 1.0f;
}

void obs_steam_reverb_apply(const float *send, const ObsListener *ears,
                            bool binaural, float level, float *left,
                            float *right) {
    if (!__atomic_load_n(&s_room_ready, __ATOMIC_ACQUIRE)) return;
    IPLSimulationOutputs room = {0};
    ipl.SourceGetOutputs(s_room, IPL_SIMULATIONFLAGS_REFLECTIONS, &room);
    room.reflections.type = IPL_REFLECTIONEFFECTTYPE_CONVOLUTION;
    room.reflections.numChannels = AMBISONIC_CHANNELS;
    room.reflections.irSize = s_ir_frames;
    float *source[1] = {(float *)send}, *field[AMBISONIC_CHANNELS];
    for (int c = 0; c < AMBISONIC_CHANNELS; ++c) field[c] = s_ambisonic[c];
    float *out_ears[2] = {s_ears[0], s_ears[1]};
    IPLAudioBuffer in = {1, OBS_SPATIAL_BLOCK, source};
    IPLAudioBuffer mid = {AMBISONIC_CHANNELS, OBS_SPATIAL_BLOCK, field};
    IPLAudioBuffer out = {2, OBS_SPATIAL_BLOCK, out_ears};
    ipl.ReflectionEffectApply(s_reflection, &room.reflections, &in, &mid, NULL);
    IPLAmbisonicsDecodeEffectParams decode = {.order = AMBISONIC_ORDER,
                                              .hrtf = s_hrtf,
                                              .orientation = space(ears),
                                              .binaural = binaural};
    ipl.AmbisonicsDecodeEffectApply(s_decode, &decode, &mid, &out);
    for (int i = 0; i < OBS_SPATIAL_BLOCK; ++i) {
        left[i] += s_ears[0][i] * level;
        right[i] += s_ears[1][i] * level;
    }
}
