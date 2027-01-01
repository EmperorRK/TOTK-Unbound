// Gives SPIR-V modules to every Vulkan driver there is: the module, a set layout and a pipeline layout read from the
// module itself, and a pipeline. Made for Metal (KosmicKrisp, MoltenVK), where a module that passes spirv-val can still
// fail in the driver's own translation. Vertex and fragment modules get a pipeline too: a fragment module after a vertex
// module put together here that writes what it reads, a vertex module alone.
//
//     spv_drivers_test [-v] [-t seconds] <folder or file>...
//
// A folder gives its *_spv.h (runtime/) and its *.spv files. VK_DRIVER_FILES chooses the driver. The device gets all the
// features it has, as in runtime/vk_device.c. The work is done in a second process that a crash or a hang ends; the next
// one goes on behind the module it died on. Each does 100 modules at most, as the drivers' compilers keep memory. One line for each module that failed, "needs" for one that asks for what the
// device lacks (no failure: the runtime has to keep away from it), a count at the end. Exit code 1: something failed.
//
//     clang -O1 -Wall -Wextra -I$TOTK_ENV/include tests/spv_drivers_test.c -L$TOTK_ENV/lib -lvulkan -Wl,-rpath,$TOTK_ENV/lib -o t && ./t runtime
#include <dirent.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

enum { MOST_IDS = 1 << 20, BINDINGS = 256, IO = 32, LINE = 400, AT_A_TIME = 100 };
enum { OP_ENTRY = 15, OP_MODE = 16, OP_CAP = 17, T_INT = 21, T_FLOAT = 22, T_VECTOR = 23, T_MATRIX = 24, T_IMAGE = 25, T_SAMPLER = 26,
       T_SAMPLED = 27, T_ARRAY = 28, T_RUNTIME = 29, T_STRUCT = 30, T_POINTER = 32, CONSTANT = 43, SPEC_CONSTANT = 50, VARIABLE = 59,
       DECORATE = 71, MEMBER_DECORATE = 72, T_ACCEL = 5341 };

static int verbose;
static unsigned patience = 60;

static void *need(void *p) {
    if (!p) fputs("out of memory\n", stderr), _exit(3);
    return p;
}

// ---- the modules
static char **files;
static int nfiles;

static int ends(const char *s, const char *with) {
    size_t n = strlen(s), k = strlen(with);
    return n > k && !strcmp(s + n - k, with);
}
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void add_path(const char *path) {
    struct stat st;
    DIR *d = !stat(path, &st) && S_ISDIR(st.st_mode) ? opendir(path) : NULL;
    if (!d) {
        files = need(realloc(files, (size_t)(nfiles + 1) * sizeof *files));
        files[nfiles++] = need(strdup(path));
        return;
    }
    for (struct dirent *e; (e = readdir(d));) {
        if (e->d_name[0] == '.' || !(ends(e->d_name, "_spv.h") || ends(e->d_name, ".spv"))) continue;
        char full[2048];
        snprintf(full, sizeof full, "%s/%s", path, e->d_name);
        add_path(full);
    }
    closedir(d);
}

static uint32_t *load(const char *path, size_t *words) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    char *text = need(malloc((size_t)size + 4));
    size_t got = fread(text, 1, (size_t)size, f);
    fclose(f);
    text[got] = 0;
    if (!ends(path, ".h")) return *words = got / 4, (uint32_t *)text;
    uint32_t *w = need(malloc(got + 4));
    size_t n = 0;
    for (char *p = strchr(text, '{'); p && (p = strstr(p, "0x")); n++) w[n] = (uint32_t)strtoul(p, &p, 16);
    free(text);
    return *words = n, w;
}

// ---- what a module says of itself
typedef struct { int set, binding, location, builtin, block, buffer_block; uint32_t at; } Id;
typedef struct { uint32_t location, kind, comps; } Io;      // kind: T_FLOAT, T_INT, or 0 for signed
typedef struct {
    const uint32_t *w;
    size_t n;
    Id *id;
    VkShaderStageFlagBits stage;
    char entry[128];
    VkDescriptorSetLayoutBinding b[BINDINGS];
    int b_set[BINDINGS], nb, depth, nin, nout;
    Io in[IO], out[IO];
    uint32_t push;
} Module;

static const uint32_t NONE[8];
static const uint32_t *def(const Module *m, uint32_t id) { return id < m->w[3] && m->id[id].at ? m->w + m->id[id].at : NONE; }
static uint32_t op(const uint32_t *d) { return d[0] & 0xffff; }
static uint32_t value(const Module *m, uint32_t id) { const uint32_t *d = def(m, id); return op(d) == CONSTANT || op(d) == SPEC_CONSTANT ? d[3] : 1; }

static uint32_t member(const Module *m, uint32_t type, uint32_t k, uint32_t what) {
    for (size_t i = 5; i < m->n && m->w[i] >> 16; i += m->w[i] >> 16)
        if (op(m->w + i) == MEMBER_DECORATE && m->w[i + 1] == type && m->w[i + 2] == k && m->w[i + 3] == what) return m->w[i + 4];
    return 0;
}
static uint32_t stride(const Module *m, uint32_t type) {
    for (size_t i = 5; i < m->n && m->w[i] >> 16; i += m->w[i] >> 16)
        if (op(m->w + i) == DECORATE && m->w[i + 1] == type && m->w[i + 2] == 6) return m->w[i + 3];
    return 16;
}
static uint32_t size_of(const Module *m, uint32_t type) {
    const uint32_t *d = def(m, type);
    uint32_t most = 0;
    switch (op(d)) {
    case T_INT: case T_FLOAT: return d[2] / 8;
    case T_VECTOR: return d[3] * size_of(m, d[2]);
    case T_MATRIX: return d[3] * 16;
    case T_ARRAY: return value(m, d[3]) * stride(m, type);
    case T_STRUCT:
        for (uint32_t k = 0; k < (d[0] >> 16) - 2; k++) {
            uint32_t end = member(m, type, k, 35) + size_of(m, d[2 + k]);
            if (end > most) most = end;
        }
        return most;
    }
    return 0;
}

static void io(const Module *m, uint32_t type, uint32_t location, Io *to, int *n) {
    const uint32_t *d = def(m, type);
    if (op(d) == T_ARRAY) {
        for (uint32_t k = 0; k < value(m, d[3]); k++) io(m, d[2], location + k, to, n);
        return;
    }
    uint32_t comps = op(d) == T_VECTOR ? d[3] : 1;
    if (op(d) == T_VECTOR) d = def(m, d[2]);
    for (int i = 0; i < *n; i++)            // a second component or blend source
        if (to[i].location == location) return;
    if (*n < IO) to[(*n)++] = (Io){location, op(d) == T_INT && d[3] ? 0 : op(d), comps};
}

static const char *resource(Module *m, uint32_t var, uint32_t type, uint32_t sc) {
    const uint32_t *d = def(m, type);
    uint32_t count = 1;
    if (op(d) == T_ARRAY) count = value(m, d[3]), type = d[2], d = def(m, type);
    else if (op(d) == T_RUNTIME) count = 64, type = d[2], d = def(m, type);
    VkDescriptorType t;
    switch (op(d)) {
    case T_SAMPLED: t = def(m, d[2])[3] == 5 ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; break;
    case T_SAMPLER: t = VK_DESCRIPTOR_TYPE_SAMPLER; break;
    case T_ACCEL: t = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR; break;
    case T_IMAGE:
        t = d[3] == 5 ? (d[7] == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER)
          : d[7] == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        break;
    case T_STRUCT: t = sc == 12 || m->id[type].buffer_block ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; break;
    default: return "a resource of a kind this test does not know";
    }
    const Id *v = &m->id[var];
    for (int i = 0; i < m->nb; i++)
        if (m->b_set[i] == v->set && (int)m->b[i].binding == v->binding) return m->b[i].descriptorType == t ? NULL : "two kinds of resource at one binding";
    if (m->nb == BINDINGS) return "too many resources for this test";
    m->b_set[m->nb] = v->set;
    m->b[m->nb++] = (VkDescriptorSetLayoutBinding){(uint32_t)v->binding, t, count, m->stage, NULL};
    return NULL;
}

static const char *examine(Module *m) {     // what is wrong, or NULL
    const uint32_t *w = m->w;
    if (m->n < 5 || w[0] != 0x07230203 || w[3] > MOST_IDS) return "not SPIR-V";
    m->id = need(malloc((w[3] + 1u) * sizeof *m->id));
    for (uint32_t i = 0; i <= w[3]; i++) m->id[i] = (Id){.location = -1, .builtin = -1};
    for (size_t i = 5; i < m->n; i += w[i] >> 16) {
        const uint32_t o = op(w + i), len = w[i] >> 16;
        if (!len || i + len > m->n) return "broken SPIR-V";
        if (o == OP_ENTRY && !m->stage) {
            static const VkShaderStageFlagBits stages[] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, VK_SHADER_STAGE_GEOMETRY_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_COMPUTE_BIT};
            if (w[i + 1] > 5) return "a stage this test does not know";
            m->stage = stages[w[i + 1]];
            snprintf(m->entry, sizeof m->entry, "%s", (const char *)(w + i + 3));
        } else if (o == DECORATE && w[i + 1] < w[3]) {
            Id *d = &m->id[w[i + 1]];
            const int v = len > 3 ? (int)w[i + 3] : 0;
            switch (w[i + 2]) {
            case 2: d->block = 1; break;
            case 3: d->buffer_block = 1; break;
            case 11: d->builtin = v; break;
            case 30: d->location = v; break;
            case 33: d->binding = v; break;
            case 34: d->set = v; break;
            }
        } else if (((o >= T_INT && o <= T_POINTER) || o == T_ACCEL) && w[i + 1] < w[3]) m->id[w[i + 1]].at = (uint32_t)i;
        else if ((o == CONSTANT || o == SPEC_CONSTANT || o == VARIABLE) && w[i + 2] < w[3]) m->id[w[i + 2]].at = (uint32_t)i;
    }
    if (!m->stage) return "no entry point";
    for (uint32_t v = 0; v < w[3]; v++) {
        const uint32_t *d = def(m, v);
        if (op(d) != VARIABLE) continue;
        const uint32_t sc = d[3], type = def(m, d[1])[3];
        const char *wrong = NULL;
        if (sc == 9) m->push = size_of(m, type);
        else if (sc == 0 || sc == 2 || sc == 12) wrong = resource(m, v, type, sc);
        else if (sc == 1 && m->id[v].location >= 0) io(m, type, (uint32_t)m->id[v].location, m->in, &m->nin);
        else if (sc == 3 && m->id[v].location >= 0) io(m, type, (uint32_t)m->id[v].location, m->out, &m->nout);
        else if (sc == 3 && m->id[v].builtin == 22) m->depth = 1;
        if (wrong) return wrong;
    }
    return NULL;
}

// A vertex module that writes a position and zeros to the locations a fragment module reads.
static size_t vertex_for(const Module *f, uint32_t *w) {
    size_t n = 5;
    uint32_t id = 1, vars[IO + 1], var_type[IO], scalar[3], vec[3][5] = {{0}}, ptr[3][5] = {{0}}, zero[3][5] = {{0}};
#define PUT(o, ...) do { const uint32_t a_[] = {__VA_ARGS__}; w[n++] = (uint32_t)(sizeof a_ / 4 + 1) << 16 | (o); memcpy(w + n, a_, sizeof a_), n += sizeof a_ / 4; } while (0)
    const uint32_t main_id = id++, void_id = id++, fn_id = id++, label = id++;
    for (int i = 0; i <= f->nin; i++) vars[i] = id++;
    PUT(OP_CAP, 1);
    PUT(14, 0, 1);
    const size_t entry = n;
    PUT(OP_ENTRY, 0, main_id, 0x6e69616d, 0);
    for (int i = 0; i <= f->nin; i++) w[n++] = vars[i];
    w[entry] = (uint32_t)(n - entry) << 16 | OP_ENTRY;
    PUT(DECORATE, vars[f->nin], 11, 0);
    for (int i = 0; i < f->nin; i++) PUT(DECORATE, vars[i], 30, f->in[i].location);
    PUT(19, void_id);
    PUT(33, fn_id, void_id);
    for (int k = 0; k < 3; k++) {
        scalar[k] = id++;
        if (k == 0) PUT(T_FLOAT, scalar[k], 32);
        else PUT(T_INT, scalar[k], 32, k == 2);
    }
    for (int i = 0; i <= f->nin; i++) {
        const int last = i == f->nin, k = last || f->in[i].kind == T_FLOAT ? 0 : f->in[i].kind == T_INT ? 1 : 2;
        const uint32_t c = last ? 4 : f->in[i].comps;
        if (!ptr[k][c]) {
            vec[k][c] = c == 1 ? scalar[k] : id++;
            if (c > 1) PUT(T_VECTOR, vec[k][c], scalar[k], c);
            ptr[k][c] = id++, zero[k][c] = id++;
            PUT(T_POINTER, ptr[k][c], 3, vec[k][c]);
            PUT(46, vec[k][c], zero[k][c]);
        }
        if (!last) var_type[i] = (uint32_t)k << 8 | c;
        PUT(VARIABLE, ptr[k][c], vars[i], 3);
    }
    PUT(54, void_id, main_id, 0, fn_id);
    PUT(248, label);
    for (int i = 0; i < f->nin; i++) PUT(62, vars[i], zero[var_type[i] >> 8][var_type[i] & 255]);
    PUT(62, vars[f->nin], zero[0][4]);
    w[n++] = 1 << 16 | 253;
    w[n++] = 1 << 16 | 56;
    w[0] = 0x07230203, w[1] = 0x10000, w[2] = 0, w[3] = id, w[4] = 0;
    return n;
}

// ---- the device
static VkInstance instance;
static VkPhysicalDevice gpus[8];
static uint32_t ngpus;
static VkDevice device;
static VkPhysicalDeviceProperties props;
static VkPhysicalDeviceFeatures have;
static VkPhysicalDeviceVulkan11Features have11;
static VkPhysicalDeviceVulkan12Features have12;
static int have_rays, have_interlock;

static int open_instance(void) {
    const char *names[1] = {VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME};
    uint32_t n = 0;
    int partial = 0;
    vkEnumerateInstanceExtensionProperties(NULL, &n, NULL);
    VkExtensionProperties *e = need(calloc(n + 1, sizeof *e));
    vkEnumerateInstanceExtensionProperties(NULL, &n, e);
    for (uint32_t i = 0; i < n; i++) partial |= !strcmp(e[i].extensionName, names[0]);
    free(e);
    const VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
    const VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app, .ppEnabledExtensionNames = names,
                                     .flags = partial ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0, .enabledExtensionCount = (uint32_t)partial};
    if (vkCreateInstance(&ci, NULL, &instance) != VK_SUCCESS) return 0;
    ngpus = 8;
    return vkEnumeratePhysicalDevices(instance, &ngpus, gpus) >= 0 && ngpus;
}

static int open_device(VkPhysicalDevice p) {
    const char *names[8];
    uint32_t n = 0, asked = 0;
    vkEnumerateDeviceExtensionProperties(p, NULL, &n, NULL);
    VkExtensionProperties *e = need(calloc(n + 1, sizeof *e));
    vkEnumerateDeviceExtensionProperties(p, NULL, &n, e);
    int subset = 0, accel = 0, query = 0, host = 0;
    for (uint32_t i = 0; i < n; i++) {
        const char *s = e[i].extensionName;
        subset |= !strcmp(s, "VK_KHR_portability_subset"), have_interlock |= !strcmp(s, "VK_EXT_fragment_shader_interlock");
        accel |= !strcmp(s, "VK_KHR_acceleration_structure"), query |= !strcmp(s, "VK_KHR_ray_query"), host |= !strcmp(s, "VK_KHR_deferred_host_operations");
    }
    free(e);
    have_rays = accel && query && host;
    VkPhysicalDeviceRayQueryFeaturesKHR rq = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rq};
    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = have_rays ? &as : NULL};
    have12 = (VkPhysicalDeviceVulkan12Features){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &f13};
    have11 = (VkPhysicalDeviceVulkan11Features){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, .pNext = &have12};
    VkPhysicalDeviceFeatures2 f = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &have11};
    vkGetPhysicalDeviceFeatures2(p, &f);
    have = f.features;
    have_rays = have_rays && rq.rayQuery;
    if (subset) names[asked++] = "VK_KHR_portability_subset";
    if (have_rays) names[asked++] = "VK_KHR_deferred_host_operations", names[asked++] = "VK_KHR_acceleration_structure", names[asked++] = "VK_KHR_ray_query";
    vkGetPhysicalDeviceProperties(p, &props);

    VkQueueFamilyProperties q[16];
    uint32_t nq = 16, family = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(p, &nq, q);
    while (family < nq && !(q[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family++;
    const float one = 1;
    const VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = &one};
    const VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi,
                                   .enabledExtensionCount = asked, .ppEnabledExtensionNames = names};
    return vkCreateDevice(p, &di, NULL, &device) == VK_SUCCESS;
}

// The first capability the device lacks, or NULL. Those the game's translator and our shaders can declare.
static const char *lacks(const Module *m) {
    for (size_t i = 5; i < m->n && op(m->w + i) == OP_CAP; i += 2) {
        const struct { uint32_t cap; int there; const char *name; } all[] = {
            {2, have.geometryShader, "Geometry"}, {3, have.tessellationShader, "Tessellation"}, {10, have.shaderFloat64, "Float64"},
            {11, have.shaderInt64, "Int64"}, {22, have.shaderInt16, "Int16"}, {32, have.shaderClipDistance, "ClipDistance"},
            {33, have.shaderCullDistance, "CullDistance"}, {35, have.sampleRateShading, "SampleRateShading"},
            {53, 0, "TransformFeedback"}, {55, have.shaderStorageImageReadWithoutFormat, "StorageImageReadWithoutFormat"},
            {56, have.shaderStorageImageWriteWithoutFormat, "StorageImageWriteWithoutFormat"}, {57, have.multiViewport, "MultiViewport"},
            {4427, (int)have11.shaderDrawParameters, "DrawParameters"}, {5254, have12.shaderOutputLayer && have12.shaderOutputViewportIndex, "ShaderViewportIndexLayer"},
            {5255, 0, "ShaderViewportMaskNV"}, {5301, 1, "ShaderNonUniform"}, {4472, have_rays, "RayQueryKHR"},
            {5363, have_interlock, "FragmentShaderSampleInterlock"}, {5378, have_interlock, "FragmentShaderPixelInterlock"}};
        for (size_t k = 0; k < sizeof all / sizeof *all; k++)
            if (all[k].cap == m->w[i + 1] && !all[k].there) return all[k].name;
    }
    return NULL;
}

// ---- one module
static VkShaderModule module(const uint32_t *w, size_t n, VkResult *r) {
    const VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n * 4, .pCode = w};
    VkShaderModule m = VK_NULL_HANDLE;
    *r = vkCreateShaderModule(device, &ci, NULL, &m);
    return m;
}

static VkResult graphics(const Module *m, VkShaderModule own, VkPipelineLayout layout, VkPipeline *out) {
    static uint32_t w[4096];
    const int fragment = m->stage == VK_SHADER_STAGE_FRAGMENT_BIT;
    VkResult r = VK_SUCCESS;
    const VkShaderModule before = fragment ? module(w, vertex_for(m, w), &r) : VK_NULL_HANDLE;
    if (r) return r;
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = fragment ? before : own, .pName = fragment ? "main" : m->entry},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = own, .pName = m->entry}};
    static const VkFormat of[3] = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32G32B32A32_UINT, VK_FORMAT_R32G32B32A32_SINT};
    VkFormat colour[8] = {0};
    VkPipelineColorBlendAttachmentState blend[8] = {{0}};
    uint32_t targets = 0;
    for (int i = 0; fragment && i < m->nout; i++) {
        const uint32_t l = m->out[i].location;
        if (l >= 8) continue;
        colour[l] = of[m->out[i].kind == T_FLOAT ? 0 : m->out[i].kind == T_INT ? 1 : 2], blend[l].colorWriteMask = 15;
        if (l >= targets) targets = l + 1;
    }
    VkVertexInputAttributeDescription at[IO];
    const VkVertexInputBindingDescription vb = {0, 16, VK_VERTEX_INPUT_RATE_VERTEX};
    for (int i = 0; i < m->nin; i++)
        at[i] = (VkVertexInputAttributeDescription){m->in[i].location, 0, m->in[i].kind == T_FLOAT ? VK_FORMAT_R32G32B32A32_SFLOAT : of[m->in[i].kind == T_INT ? 1 : 2], 0};
    const uint32_t attributes = fragment ? 0 : (uint32_t)m->nin;
    const VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .vertexBindingDescriptionCount = attributes != 0,
        .pVertexBindingDescriptions = &vb, .vertexAttributeDescriptionCount = attributes, .pVertexAttributeDescriptions = at};
    const VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    const VkViewport view = {0, 0, 64, 64, 0, 1};
    const VkRect2D all = {{0, 0}, {64, 64}};
    const VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &view, .scissorCount = 1, .pScissors = &all};
    const VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1};
    const VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    const VkPipelineDepthStencilStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = 1, .depthWriteEnable = 1, .depthCompareOp = VK_COMPARE_OP_ALWAYS};
    const VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = targets, .pAttachments = blend};
    const VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = targets, .pColorAttachmentFormats = colour,
        .depthAttachmentFormat = !fragment || m->depth || !targets ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_UNDEFINED};
    const VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = fragment ? 2 : 1, .pStages = st,
        .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pDepthStencilState = &ds,
        .pColorBlendState = &cb, .layout = layout};
    r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gi, NULL, out);
    vkDestroyShaderModule(device, before, NULL);
    return r;
}

// 'o' it works, 'F' it failed, 'n' it needs what is not there; why in text.
static char try_one(const char *path, char text[LINE]) {
    Module m = {0};
    *text = 0;
    if (!(m.w = load(path, &m.n))) return snprintf(text, LINE, "cannot be read"), 'F';
    const char *wrong = examine(&m), *missing = wrong ? NULL : lacks(&m);
    char verdict = 'o';
    VkResult r = VK_SUCCESS;
    VkShaderModule own = VK_NULL_HANDLE;
    VkDescriptorSetLayout sets[8] = {0};
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    uint32_t nsets = 0;
    const char *step = "module";
    if (wrong) verdict = 'F', snprintf(text, LINE, "%s", wrong);
    else if (missing) verdict = 'n', snprintf(text, LINE, "%s", missing);
    else if (m.push > props.limits.maxPushConstantsSize) verdict = 'F', snprintf(text, LINE, "%u bytes of push constants, the device takes %u", m.push, props.limits.maxPushConstantsSize);
    else {
        own = module(m.w, m.n, &r);
        for (int i = 0; i < m.nb; i++) if (m.b_set[i] < 8 && (uint32_t)m.b_set[i] >= nsets) nsets = (uint32_t)m.b_set[i] + 1;
        for (uint32_t s = 0; !r && s < nsets; s++) {
            VkDescriptorSetLayoutBinding b[BINDINGS];
            uint32_t n = 0;
            for (int i = 0; i < m.nb; i++) if (m.b_set[i] == (int)s) b[n++] = m.b[i];
            const VkDescriptorSetLayoutCreateInfo si = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = n, .pBindings = b};
            step = "set layout", r = vkCreateDescriptorSetLayout(device, &si, NULL, &sets[s]);
        }
        const VkPushConstantRange range = {m.stage, 0, (m.push + 3) & ~3u};
        const VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = nsets, .pSetLayouts = sets,
                                               .pushConstantRangeCount = m.push != 0, .pPushConstantRanges = &range};
        if (!r) step = "pipeline layout", r = vkCreatePipelineLayout(device, &li, NULL, &layout);
        if (!r && m.stage == VK_SHADER_STAGE_COMPUTE_BIT) {
            const VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
                .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = m.stage, .module = own, .pName = m.entry}};
            step = "compute pipeline", r = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, NULL, &pipe);
        } else if (!r && (m.stage & (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT))) step = "graphics pipeline", r = graphics(&m, own, layout, &pipe);
        else if (!r) snprintf(text, LINE, "module only: its stage gets no pipeline here");
        if (r) verdict = 'F', snprintf(text, LINE, "%s: VkResult %d", step, (int)r);
        vkDestroyPipeline(device, pipe, NULL);
        vkDestroyPipelineLayout(device, layout, NULL);
        for (uint32_t s = 0; s < nsets; s++) vkDestroyDescriptorSetLayout(device, sets[s], NULL);
        vkDestroyShaderModule(device, own, NULL);
    }
    free(m.id);
    free((void *)m.w);
    return verdict;
}

// ---- the second process: lines "<number>" before a module and "<verdict> <milliseconds> <why>" after it
static int work(const char *gpu, const char *from) {
    const int g = atoi(gpu);
    if (!open_instance() || (uint32_t)g >= ngpus || !open_device(gpus[g])) return puts("! no device"), 3;
    printf("= %s, %s\n", props.deviceName, have_interlock ? "with interlock" : "no interlock");
    const int first = atoi(from);
    for (int i = first; i < nfiles && i < first + AT_A_TIME; i++) {
        char text[LINE];
        struct timespec a, b;
        printf("%d\n", i);
        fflush(stdout);
        alarm(patience);
        clock_gettime(CLOCK_MONOTONIC, &a);
        const char v = try_one(files[i], text);
        clock_gettime(CLOCK_MONOTONIC, &b);
        printf("%c %.1f %s\n", v, (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6, text);
        fflush(stdout);
    }
    alarm(0);
    vkDestroyDevice(device, NULL);
    vkDestroyInstance(instance, NULL);
    return 0;
}

int main(int argc, char **argv) {
    const char *gpu = NULL, *from = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) patience = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--work") && i + 2 < argc) gpu = argv[i + 1], from = argv[i + 2], i += 2;
        else add_path(argv[i]);
    }
    if (!nfiles) return fputs("usage: spv_drivers_test [-v] [-t seconds] <folder or file>...\n", stderr), 2;
    qsort(files, (size_t)nfiles, sizeof *files, by_name);
    if (gpu) return work(gpu, from);

    if (!open_instance()) return fputs("no Vulkan device\n", stderr), 2;
    int bad = 0;
    for (uint32_t g = 0; g < ngpus; g++) {
        VkPhysicalDeviceDriverProperties d = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 p = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &d};
        vkGetPhysicalDeviceProperties2(gpus[g], &p);
        printf("%s, %s %s: %d modules\n", p.properties.deviceName, d.driverName, d.driverInfo, nfiles);
        int next = 0, good = 0, failed = 0, without = 0;
        double spent = 0, most = 0;
        while (next < nfiles) {
            int pipes[2], at = -1, done = 1;
            char number[2][16], line[LINE + 64];
            snprintf(number[0], 16, "%u", g), snprintf(number[1], 16, "%d", next);
            fflush(stdout);
            if (pipe(pipes)) return 2;
            const pid_t child = fork();
            if (!child) {
                char **a = need(calloc((size_t)argc + 4, sizeof *a));
                memcpy(a, argv, (size_t)argc * sizeof *a);
                a[argc] = "--work", a[argc + 1] = number[0], a[argc + 2] = number[1];
                dup2(pipes[1], 1), close(pipes[0]), close(pipes[1]);
                execv(argv[0], a);
                _exit(3);
            }
            close(pipes[1]);
            FILE *f = fdopen(pipes[0], "r");
            while (f && fgets(line, sizeof line, f)) {
                char *end;
                const long n = strtol(line, &end, 10);
                if (end != line) { at = (int)n, done = 0; continue; }
                if (at < 0 || done || !strchr("oFn", *line)) continue;
                const double ms = strtod(line + 1, &end);
                line[strcspn(line, "\n")] = 0;
                done = 1, spent += ms, most = ms > most ? ms : most;
                good += *line == 'o', failed += *line == 'F', without += *line == 'n';
                const char *name = strrchr(files[at], '/') ? strrchr(files[at], '/') + 1 : files[at];
                if (verbose || *line != 'o') printf("  %s %s%s (%.0f ms)\n", *line == 'o' ? "ok    " : *line == 'F' ? "FAILED" : "needs ", name, end, ms);
                fflush(stdout);         // what is known stays known if somebody ends this
            }
            if (f) fclose(f);
            int status = 0;
            waitpid(child, &status, 0);
            if (at < 0) { printf("  the device could not be opened (status %#x)\n", status), failed++; break; }
            if (!done) {
                const char *name = strrchr(files[at], '/') ? strrchr(files[at], '/') + 1 : files[at];
                const int sig = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
                printf("  FAILED %s %s (signal %d)\n", name, sig == SIGALRM ? "hangs the driver" : "ends the process", sig), failed++;
            }
            next = at + 1;
        }
        printf("  %d work, %d failed, %d need what the device lacks; %.1f s in all, %.0f ms at most\n", good, failed, without, spent / 1e3, most);
        bad |= failed;
    }
    vkDestroyInstance(instance, NULL);
    return bad != 0;
}
