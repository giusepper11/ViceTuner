/* Real OGM and Lab 34 state transitions, synthetic Vulkan/NGP and display. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "vt_lsfg.h"
#include "bridge.h"

#define HANDLE(type, n) ((type)(uintptr_t)(n))
static struct radv_context ctx;
static struct radv_resource buffers[4];
static vt_lsfg_frame frames[3];
/* Trace alphabet: o/f/r/x open/profile/reset/close, b/p/g/d begin/copy/record/discard,
 * s/c submit/complete, A/M/B/C flip attempts, D/E drain/end, a/b/c retire.
 * Only a successful confirmation may advance the display tag. */
static char events[128];
static unsigned pos, tag, copies, barriers, timing;
static int stalled;
static enum {
    OK, OPEN_FAIL, FLOW_FAIL, NO_MEMORY, ALIAS, RECORD_FAIL, GPU_TIMEOUT,
    COMPLETE_FAIL, LATE, LATE_GPU, MID_TIMEOUT, MID_STALE, REAL_TIMEOUT, REAL_STALE
} fault;

static void event(char c)
{
    assert(pos + 1 < sizeof events);
    events[pos++] = c;
    events[pos] = 0;
}

int ngp_open(struct radv_context *c, PFN_vkGetDeviceProcAddr get)
{
    assert(c == &ctx && get);
    event('o');
    return fault == OPEN_FAIL;
}
int ngp_flow(unsigned flow)
{
    assert(flow == 33);
    event('f');
    return fault != FLOW_FAIL;
}
void ngp_reset(void) { event('r'); }
void ngp_close(void) { event('x'); }
int ngp_record(VkCommandBuffer cmd, const struct final_surface *a,
               const struct final_surface *b, const struct radv_resource *mid)
{
    assert(cmd && ngp_adjacent(a,b) && mid == buffers + 3);
    assert(copies && copies == barriers);
    event('g');
    return fault == RECORD_FAIL;
}
int ngp_complete(void)
{
    assert(events[pos-1] == 's');
    event('c');
    return fault == COMPLETE_FAIL;
}

static VKAPI_ATTR void VKAPI_CALL copy_image(VkCommandBuffer cmd, VkImage image,
    VkImageLayout layout, VkBuffer dst, uint32_t count, const VkBufferImageCopy *region)
{
    assert(cmd && layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && count == 1);
    assert(region->imageExtent.width == 1920 && region->imageExtent.height == 1080);
    assert(!region->bufferRowLength && region->imageSubresource.layerCount == 1);
    assert((uintptr_t)image + 10 == (uintptr_t)dst);
    assert(copies == barriers);
    copies++;
    event('p');
}
static VKAPI_ATTR void VKAPI_CALL barrier(VkCommandBuffer cmd, VkPipelineStageFlags src,
    VkPipelineStageFlags dst, VkDependencyFlags flags, uint32_t n, const VkMemoryBarrier *m,
    uint32_t nb, const VkBufferMemoryBarrier *b, uint32_t ni, const VkImageMemoryBarrier *i)
{
    assert(cmd && !flags && !nb && !b && !ni && !i && n == 1);
    assert(src == VK_PIPELINE_STAGE_TRANSFER_BIT && dst == VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    assert(m->srcAccessMask == VK_ACCESS_TRANSFER_WRITE_BIT &&
           m->dstAccessMask == VK_ACCESS_SHADER_READ_BIT);
    barriers++;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL resolve(VkDevice d, const char *name)
{
    assert(d == ctx.device);
    if (!strcmp(name, "vkCmdCopyImageToBuffer")) return (PFN_vkVoidFunction)copy_image;
    assert(!strcmp(name, "vkCmdPipelineBarrier"));
    return (PFN_vkVoidFunction)barrier;
}
static VkCommandBuffer begin(void *u, const struct radv_resource **mid)
{
    assert(u == &ctx);
    event('b');
    *mid = fault == ALIAS ? buffers : buffers + 3;
    return fault == NO_MEMORY ? NULL : HANDLE(VkCommandBuffer,1);
}
static void discard(void *u, VkCommandBuffer cmd)
{
    assert(u == &ctx && cmd);
    event('d');
}
static int submit(void *u, VkCommandBuffer cmd)
{
    assert(u == &ctx && cmd && events[pos-1] == 'g');
    event('s');
    return fault != GPU_TIMEOUT;
}
static int in_time(void *u, const vt_lsfg_frame *f)
{
    assert(u == &ctx && f->lease);
    timing++;
    return fault != LATE && !(fault == LATE_GPU && timing == 2);
}
static uint64_t present(void *u, const vt_lsfg_frame *f, const struct radv_resource *mid)
{
    assert(u == &ctx);
    if (mid) {
        assert(mid == buffers + 3 && events[pos-1] == 'c');
        event('M');
        if (fault == MID_TIMEOUT) return 0;
        if (fault == MID_STALE) return tag;
    } else {
        event('A' + ((vt_lsfg_frame *)f->lease - frames));
        if (fault == REAL_TIMEOUT) return 0;
        if (fault == REAL_STALE) return tag;
    }
    return ++tag;
}
static int drain(void *u, int ending)
{
    assert(u == &ctx);
    event(ending ? 'E' : 'D');
    return !stalled;
}
static void retire(void *u, const vt_lsfg_frame *f)
{
    assert(u == &ctx);
    event('a' + ((vt_lsfg_frame *)f->lease - frames));
}

static vt_lsfg_owner owner = { &ctx, &ctx, resolve, begin, discard, submit,
                               in_time, present, drain, retire };
static void start(int enabled, int failure)
{
    pos = tag = copies = barriers = timing = stalled = 0;
    fault = failure;
    ctx.device = HANDLE(VkDevice,1);
    for (unsigned i=0; i<4; ++i) {
        buffers[i] = (struct radv_resource){.buffer=HANDLE(VkBuffer,i+11),
            .size=LAB_WORDS*4, .type=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
        if (i<3)
            frames[i] = (vt_lsfg_frame){
                {ctx.device,HANDLE(VkImage,i+1),{1920,1080,1},VK_FORMAT_B8G8R8A8_SRGB,
                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_SAMPLE_COUNT_1_BIT,7,i},buffers+i,frames+i};
    }
    assert(vt_lsfg_open(&owner, enabled));
    assert(!vt_lsfg_open(&owner, enabled));
}
static void seed(void)
{
    start(1,OK);
    assert(vt_lsfg_push(frames,0) == VT_LSFG_SEED);
    assert(!strcmp(events,"ofAr"));
}
static void expect(const char *expected)
{
    if (strcmp(events,expected)) fprintf(stderr,"expected %s, got %s\n",expected,events);
    assert(!strcmp(events,expected));
}
int main(void)
{
    assert(!vt_lsfg_open(NULL,1));
    assert(vt_lsfg_push(frames,0) == VT_LSFG_INVALID);
    seed();
    assert(vt_lsfg_push(frames,0) == VT_LSFG_INVALID);
    vt_lsfg_frame missing = frames[1];
    missing.lease = NULL;
    assert(vt_lsfg_push(&missing,0) == VT_LSFG_INVALID);
    expect("ofAr");
    assert(vt_lsfg_push(frames+1,0) == VT_LSFG_X2);
    assert(vt_lsfg_push(frames+2,0) == VT_LSFG_X2);
    assert(copies == 3 && barriers == 3 && tag == 5);
    assert(vt_lsfg_close());
    expect("ofArbppgscMBabpgscMCbExc");

    for (int i=0; i<3; i++) {
        start(i!=0,i==1 ? OPEN_FAIL : i==2 ? FLOW_FAIL : OK);
        assert(vt_lsfg_push(frames,0) == VT_LSFG_DIRECT);
        assert(vt_lsfg_push(frames+1,0) == VT_LSFG_DIRECT);
        assert(vt_lsfg_close());
        expect(i==0 ? "ABaEb" : i==1 ? "oxABaEb" : "ofxABaEb");
    }
    start(1,OK);
    for (int i=0; i<2; ++i) {
        frames[i].color.extent = (VkExtent3D){3840,2160,1};
        buffers[i].size = 3840*2160*4;
        assert(vt_lsfg_push(frames+i,0) == VT_LSFG_DIRECT);
    }
    assert(vt_lsfg_close());
    expect("ofArBraExb");
    for (int i=0; i<9; i++) {
        seed();
        ogm_image *b = &frames[1].color;
        switch (i) {
        case 0: break; /* cut */
        case 1: b->session++; break;
        case 2: b->sequence++; break;
        case 3: b->extent = (VkExtent3D){3840,2160,1};
                buffers[1].size = 3840*2160*4; break;
        case 4: b->layout = VK_IMAGE_LAYOUT_UNDEFINED; break;
        case 5: b->format = VK_FORMAT_R8G8B8A8_UNORM; break;
        case 6: frames[1].packed = NULL; break;
        case 7: frames[1].packed = buffers; break;
        case 8: b->image = frames[0].color.image; break;
        }
        assert(vt_lsfg_push(frames+1,i==0) == VT_LSFG_DIRECT);
        assert(vt_lsfg_close());
        expect("ofArBraExb");
    }
    const struct { int failure; const char *trace; } cases[] = {
        {NO_MEMORY,"ofArbBra"}, {ALIAS,"ofArbpprdBra"},
        {RECORD_FAIL,"ofArbppgrdBra"}, {GPU_TIMEOUT,"ofArbppgsDBra"},
        {COMPLETE_FAIL,"ofArbppgscBra"}, {LATE,"ofArBra"},
        {LATE_GPU,"ofArbppgscBra"}, {MID_TIMEOUT,"ofArbppgscMDBra"},
        {MID_STALE,"ofArbppgscMDBra"}
    };
    for (unsigned i=0; i<sizeof cases/sizeof cases[0]; i++) {
        seed();
        fault = cases[i].failure;
        assert(vt_lsfg_push(frames+1,0) == VT_LSFG_DIRECT);
        expect(cases[i].trace);
        fault = OK;
        copies = barriers = 0;
        assert(vt_lsfg_push(frames+2,0) == VT_LSFG_X2);
        assert(copies == 2 && vt_lsfg_close());
    }
    /* A cut after an actual X2 pair must invalidate the packed history. */
    seed();
    assert(vt_lsfg_push(frames+1,0) == VT_LSFG_X2);
    assert(vt_lsfg_push(frames+2,1) == VT_LSFG_DIRECT);
    assert(vt_lsfg_close());
    expect("ofArbppgscMBaCrbExc");

    /* The initial flip can time out before there is a previous lease. */
    start(1,REAL_TIMEOUT);
    assert(vt_lsfg_push(frames,0) == VT_LSFG_BLOCKED);
    assert(vt_lsfg_close());
    expect("ofAExa");

    int blocked[] = {GPU_TIMEOUT,MID_TIMEOUT,REAL_TIMEOUT,REAL_STALE};
    for (unsigned i=0; i<4; i++) {
        seed();
        fault = blocked[i];
        stalled = 1;
        assert(vt_lsfg_push(frames+1,0) == VT_LSFG_BLOCKED);
        assert(vt_lsfg_push(frames+2,0) == VT_LSFG_INVALID);
        assert(!vt_lsfg_close());
        assert(!strpbrk(events,"ax"));
        stalled = 0;
        assert(vt_lsfg_close() && vt_lsfg_close());
        assert(!strcmp(events+pos-4,"Exab"));
    }
    seed();
    stalled = 1;
    assert(!vt_lsfg_close());
    stalled = 0;
    assert(vt_lsfg_close());
    expect("ofArEExa");
    puts("ViceTuner OGM Flow 33 X2 host contract passed");
}
