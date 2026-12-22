/* Host test with real Vulkan images, command submission and fence.
 * Only the optional private build runs NGP. Display events are simulated. */
#include "vt_lsfg.h"
#include "bridge.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef VT_PRIVATE_GRAPH
#include "../display_pattern.h"
#endif

#define VK(expr) assert((expr) == VK_SUCCESS)
static struct radv_context ctx;
static VkQueue queue;
static VkCommandPool pool;
static VkCommandBuffer cmd;
static VkFence fence;
static struct radv_resource images[3], packed[3], output;
static unsigned flips, retired;
enum { PIXELS = LAB_W * LAB_H };

#ifndef VT_PRIVATE_GRAPH
/* A sentinel detects missed execution without emulating interpolation. */
#define SENTINEL 0x1234abcdu
int ngp_open(struct radv_context *c, PFN_vkGetDeviceProcAddr get)
{
    assert(c == &ctx && get);
    return 0;
}
int ngp_flow(unsigned flow) { return flow == 33; }
void ngp_close(void) {}
void ngp_reset(void) {}
int ngp_complete(void) { return vkGetFenceStatus(ctx.device, fence); }
int ngp_record(VkCommandBuffer cb, const struct final_surface *a,
               const struct final_surface *b, const struct radv_resource *mid)
{
    assert(ngp_adjacent(a,b));
    vkCmdFillBuffer(cb, mid->buffer, 0, VK_WHOLE_SIZE, SENTINEL);
    return 0;
}
#endif

static VkCommandBuffer begin(void *user, const struct radv_resource **mid)
{
    (void)user;
    *mid = &output;
    VK(vkResetCommandPool(ctx.device,pool,0));
    VkCommandBufferBeginInfo info = {.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cmd,&info));
    return cmd;
}
static void discard(void *user, VkCommandBuffer cb)
{
    (void)user;
    (void)cb;
    assert(0 && "unexpected recording failure");
}
static int submit(void *user, VkCommandBuffer cb)
{
    (void)user;
    VkMemoryBarrier visible = {.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask=VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT,0,1,&visible,0,NULL,0,NULL);
    VK(vkEndCommandBuffer(cb));
    VkSubmitInfo info = {.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount=1,.pCommandBuffers=&cb};
    VK(vkResetFences(ctx.device,1,&fence));
    VK(vkQueueSubmit(queue,1,&info,fence));
    VK(vkWaitForFences(ctx.device,1,&fence,VK_TRUE,120000000000ull));
    return 1;
}
/* Three independent 1080p leases. The square moves 32 pixels per frame. */
static uint32_t pixel(unsigned k, unsigned x, unsigned y)
{
    if (x - (800 + 32*k) < 192 && y - 444 < 192)
        return 0xffe0f0ffu;
    return ((x/48 + y/48) & 1) ? 0xff181020u : 0xff203040u;
}
static void prepare_images(void)
{
    const struct radv_resource *unused;
    struct radv_resource upload = {0};
    VK(radv_allocate(&ctx,&upload,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                     VK_FORMAT_UNDEFINED,(VkExtent3D){0},3*PIXELS*4));
    void *mapping;
    VK(vkMapMemory(ctx.device,upload.memory,0,VK_WHOLE_SIZE,0,&mapping));
    uint32_t *data = mapping;
    for (unsigned k=0; k<3; k++)
        for (unsigned i=0; i<PIXELS; i++)
            data[k*PIXELS+i] = pixel(k,i%LAB_W,i/LAB_W);
    VkMappedMemoryRange range = {.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
        .memory=upload.memory,.size=VK_WHOLE_SIZE};
    VK(vkFlushMappedMemoryRanges(ctx.device,1,&range));
    vkUnmapMemory(ctx.device,upload.memory);
    begin(NULL,&unused);
    for (unsigned k=0; k<3; ++k) {
        VkImageMemoryBarrier b = {.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .image=images[k].image, .oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,
            .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
            .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0,0,NULL,0,NULL,1,&b);
        VkBufferImageCopy region = {.bufferOffset=k*PIXELS*4,
            .imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent=images[k].extent};
        vkCmdCopyBufferToImage(cmd,upload.buffer,b.image,b.newLayout,1,&region);
        b.oldLayout = b.newLayout;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0,0,NULL,0,NULL,1,&b);
    }
    submit(NULL,cmd);
    radv_release(&ctx,&upload);
}
static const uint32_t *read_buffer(const struct radv_resource *r)
{
    void *ptr;
    VkMappedMemoryRange range = {.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
        .memory=r->memory,.size=VK_WHOLE_SIZE};
    VK(vkMapMemory(ctx.device,r->memory,0,VK_WHOLE_SIZE,0,&ptr));
    VK(vkInvalidateMappedMemoryRanges(ctx.device,1,&range));
    return ptr;
}
static int in_time(void *user, const vt_lsfg_frame *f)
{
    (void)user;
    return f->color.sequence <= 2;
}
static uint64_t present(void *user, const vt_lsfg_frame *f, const struct radv_resource *mid)
{
    (void)user;
    /* A M B M C, cut to A, then M B with fresh history. */
    static const unsigned sequence[] = {0,1,1,2,2,0,1,1};
    assert(flips < sizeof sequence/sizeof sequence[0]);
    unsigned seq = sequence[flips];
    assert(f->color.sequence == seq && f->color.session == (flips<5 ? 1u : 2u));
    assert((mid != NULL) == (flips==1 || flips==3 || flips==6));
    if (mid) {
        VK(vkGetFenceStatus(ctx.device,fence));
        for (unsigned k=seq-1; k<=seq; ++k) {
            const uint32_t *p = read_buffer(packed+k);
            for (unsigned i=0; i<PIXELS; ++i)
                assert(p[i] == pixel(k,i%LAB_W,i/LAB_W));
            vkUnmapMemory(ctx.device,packed[k].memory);
        }
        const uint32_t *out = read_buffer(mid);
#ifdef VT_PRIVATE_GRAPH
        const uint32_t *linear = ngp_pixels();
        assert(linear);
        static uint32_t first[PIXELS];
        if (flips == 1) memcpy(first,linear,sizeof first);
        if (flips == 6) {
            assert(!memcmp(first,linear,sizeof first));
            puts("Post-cut replay matched the first midpoint byte for byte");
        }
        uint64_t sum = 0;
        unsigned bright = 0;
        for (unsigned y=0; y<LAB_H; ++y) {
            for (unsigned x=0; x<LAB_W; ++x) {
                uint32_t v = linear[y*LAB_W+x];
                assert(v == out[display_tile(x,y,LAB_COLS)]);
                if (((v>>8)&255) > 144) {
                    sum += x;
                    bright++;
                }
            }
        }
        assert(bright);
        double center = (double)sum/bright;
        double start = 895.5 + 32*(seq-1);
        printf("Pair %u: square x %.1f -> %.2f -> %.1f, %u bright pixels\n",
               seq,start,center,start+32,bright);
        assert(center > start && center < start+32);
#else
        for (unsigned i=0; i<LAB_WORDS; ++i) assert(out[i] == SENTINEL);
#endif
        vkUnmapMemory(ctx.device,mid->memory);
    }
    return ++flips;
}
static int drain(void *user, int ending)
{
    (void)user;
    return ending && vkGetFenceStatus(ctx.device,fence) == VK_SUCCESS;
}
static void retire(void *user, const vt_lsfg_frame *f)
{
    (void)user;
    static const unsigned retirement[] = {3,5,6,8,8};
    assert(retired < sizeof retirement/sizeof retirement[0]);
    assert(flips == retirement[retired] && f->color.sequence == retired%3);
    assert(f->color.session == (retired<3 ? 1u : 2u));
    retired++;
}
int main(void)
{
    VkInstance instance;
    VkApplicationInfo app = {.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.apiVersion=VK_API_VERSION_1_2};
    VkInstanceCreateInfo init = {.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    VK(vkCreateInstance(&init,NULL,&instance));
    uint32_t n = 1;
    VkPhysicalDevice physical;
    VkResult rc = vkEnumeratePhysicalDevices(instance,&n,&physical);
    assert((rc == VK_SUCCESS || rc == VK_INCOMPLETE) && n);
    VkQueueFamilyProperties families[32];
    n = 32;
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,families);
    unsigned family = 0;
    while (family<n && !(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT)) family++;
    assert(family<n);
    float priority = 1;
    VkDeviceQueueCreateInfo qc = {.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex=family,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo dc = {.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount=1,.pQueueCreateInfos=&qc};
    VK(vkCreateDevice(physical,&dc,NULL,&ctx.device));
    vkGetPhysicalDeviceMemoryProperties(physical,&ctx.memory);
    vkGetDeviceQueue(ctx.device,family,0,&queue);
#define LOAD(name) ctx.name = vk##name;
    RADV_FUNCTIONS(LOAD)
#undef LOAD
    VkCommandPoolCreateInfo pc = {.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .queueFamilyIndex=family};
    VK(vkCreateCommandPool(ctx.device,&pc,NULL,&pool));
    VkCommandBufferAllocateInfo alloc = {.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.commandBufferCount=1,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY};
    VK(vkAllocateCommandBuffers(ctx.device,&alloc,&cmd));
    VkFenceCreateInfo fc = {.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(ctx.device,&fc,NULL,&fence));
    for (unsigned k=0; k<3; k++) {
        VK(radv_allocate(&ctx,images+k,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            VK_FORMAT_B8G8R8A8_SRGB,(VkExtent3D){LAB_W,LAB_H,1},0));
        VK(radv_allocate(&ctx,packed+k,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            VK_FORMAT_UNDEFINED,(VkExtent3D){0},PIXELS*4));
    }
    VK(radv_allocate(&ctx,&output,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_FORMAT_UNDEFINED,(VkExtent3D){0},LAB_WORDS*4));
    prepare_images();
    vt_lsfg_owner owner = {NULL,&ctx,vkGetDeviceProcAddr,begin,discard,submit,
                           in_time,present,drain,retire};
    assert(vt_lsfg_open(&owner,1));
    for (unsigned i=0; i<5; ++i) {
        unsigned k = i%3;
        vt_lsfg_frame f = {{ctx.device,images[k].image,images[k].extent,images[k].format,
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_SAMPLE_COUNT_1_BIT,1+i/3,k},packed+k,images+k};
        vt_lsfg_result expected = i==3 ? VT_LSFG_DIRECT : i ? VT_LSFG_X2 : VT_LSFG_SEED;
        assert(vt_lsfg_push(&f,i==3) == expected);
    }
    assert(vt_lsfg_close() && retired == 5 && flips == 8);
    for (unsigned k=0; k<3; ++k) {
        radv_release(&ctx,images+k);
        radv_release(&ctx,packed+k);
    }
    radv_release(&ctx,&output);
    assert(!ctx.live && !ctx.allocated);
    vkDestroyFence(ctx.device,fence,NULL);
    vkDestroyCommandPool(ctx.device,pool,NULL);
    vkDestroyDevice(ctx.device,NULL);
    vkDestroyInstance(instance,NULL);
#ifdef VT_PRIVATE_GRAPH
    puts("Private NGP Flow 33 passed with simulated display");
#else
    puts("Vulkan OGM copies and fence passed with synthetic output and simulated display");
#endif
}
