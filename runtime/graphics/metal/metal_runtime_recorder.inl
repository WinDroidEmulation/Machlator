// metal_runtime.cpp, part: the screen recorder's pictures (the file itself: media/game_recorder.cpp).
// Included by metal_runtime.cpp inside its anonymous namespace, before metal_runtime_submit_commit.inl.
//
// A phone's own recorder takes its picture from the compositor at its own beat: frames that frame generation put between
// the game's are missed or doubled, and the video seems to stutter where the game did not. Here every picture that goes to
// the screen, generated or not, passes present_image_now() on the pacer's thread; right before it is shown the GPU copies
// it into an image of the video encoder's surface, and the file gets the moment it was shown.
//
//   pacer (copy_locked): takes a free encoder image, submits one blit, goes on. Never waits; no free image = the frame is
//       missing in the file only.
//   recorder's thread: waits for the blit, hands the image to the encoder, fetches free ones. Its present waits on no
//       semaphore, so that the queue is not held (present_image_now says why).
//
// The images of a pre-rotated swapchain are recorded as they lie and the file says how to turn them, as a phone's camera
// does. What Android draws over the game (the on-screen controls, the panel, the mark of the recording) is not in these
// images; the launcher's HUD is, when the player wants it: the launcher draws the card once more in the video's size
// (RecordedHud.kt) and set_hud() takes it, copy_locked() blends it over every picture until the next one comes.

namespace recorder {

// All a surface can have (Android's BufferQueue). An encoder keeps many for itself: with the 16 allowed here at first no
// recording began on an Adreno 825 (c2.qti.avc.encoder, logs of 2026-12-19).
constexpr uint32_t kMaxImages = 64;

constexpr uint32_t kHudSlots = 6;  // cards at once: the newest and those pictures under way still show

struct Shot {
    uint32_t image = 0;
    int64_t shown_ns = 0;
    int hud = -1;  // the card it shows
};

struct Target {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D ext{};
    uint32_t rotation = 0;  // the game's swapchain when the recording began
    uint32_t held_max = 0;  // images that may be away from the encoder at once
    std::vector<VkImage> images;
    VkCommandPool pool = VK_NULL_HANDLE;  // under the queue mutex (copy_locked)
    VkCommandBuffer cmds[kMaxImages]{};
    VkFence copied[kMaxImages]{};
    VkFence acquired = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    // The HUD's pass; no pipeline = the video goes without it.
    VkRenderPass hud_pass = VK_NULL_HANDLE;
    VkPipeline hud_pipe = VK_NULL_HANDLE;
    VkPipelineLayout hud_layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout hud_dsl = VK_NULL_HANDLE;
    VkDescriptorPool hud_pool = VK_NULL_HANDLE;
    VkImageView views[kMaxImages]{};
    VkFramebuffer fbs[kMaxImages]{};
};

constexpr uint32_t kHudFs[] = {
#include "shaders/recorder_hud.frag.spv.inc"
};
struct HudPush {
    int32_t target[4];  // quarter turns, the image's width and height
    int32_t card[4];    // x, y, width, height in the upright picture
};
struct HudCard {
    vk::VkAllocatedBuffer buf{};
    VkDescriptorSet set = VK_NULL_HANDLE;
    int32_t x = 0, y = 0;
    uint32_t w = 0, h = 0;
};

// Held while a card is written (set_hud) and while the cards are made or freed: before g_mtx, never with the queue mutex.
std::mutex g_hud_mtx;
HudCard g_hud_cards[kHudSlots];
int g_hud_now = -1;  // g_mtx; the card new pictures show

std::mutex g_mtx;  // after the queue mutex; everything below but the atomics
std::condition_variable g_cv;
Target g_target;               // written by the recorder's thread while g_on is false
std::vector<uint32_t> g_free;  // images the encoder gave back
std::deque<Shot> g_shots;      // being copied, in order
std::atomic<bool> g_on{false};
bool g_stop = false;
RecordingState g_state;
std::atomic<uint64_t> g_frames{0}, g_missed{0};
// Where the encoder's images were when a picture found none: waiting for the GPU's copy (summed over the missed ones). g_mtx.
uint64_t g_missed_copying = 0;
std::atomic<int64_t> g_began_ns{0};
std::atomic<int64_t> g_last_shown_ns{0}, g_step_ns{16'666'667};  // how far apart pictures are shown, smoothed

void note_shown(int64_t at) {
    const int64_t step = at - g_last_shown_ns.exchange(at, std::memory_order_relaxed);
    if (step <= 0 || step > 200'000'000) return;
    const int64_t s = g_step_ns.load(std::memory_order_relaxed);
    g_step_ns.store(s + (step - s) / 16, std::memory_order_relaxed);
}

// The card over encoder image `i` (COLOR_ATTACHMENT layout, PRESENT_SRC afterwards). Only the card's own pixels are touched.
void draw_hud(VkCommandBuffer cmd, const Target& t, uint32_t i, const HudCard& card) {
    const VkExtent2D upright = present_up::rotated_extent(t.rotation, t.ext);
    const VkRect2D area = present_up::rotated_rect(t.rotation, upright, card.x, card.y, card.w, card.h);
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = t.hud_pass;
    rp.framebuffer = t.fbs[i];
    rp.renderArea = area;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0.0f, 0.0f, static_cast<float>(t.ext.width), static_cast<float>(t.ext.height), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &area);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, t.hud_pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, t.hud_layout, 0, 1, &card.set, 0, nullptr);
    const HudPush push{{static_cast<int32_t>(t.rotation), static_cast<int32_t>(t.ext.width), static_cast<int32_t>(t.ext.height), 0},
                       {card.x, card.y, static_cast<int32_t>(card.w), static_cast<int32_t>(card.h)}};
    vkCmdPushConstants(cmd, t.hud_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}

// The launcher's card for the pictures from now on: premultiplied RGBA8, `row` bytes from line to line, at (x, y) of the
// upright video. Null = no card. False: not taken (no recording, or every place is still in use); it is sent again anyway.
bool set_hud(const uint8_t* pixels, uint32_t row, int32_t x, int32_t y, uint32_t w, uint32_t h) {
    std::lock_guard hud_lk(g_hud_mtx);
    int free = -1;
    {
        std::lock_guard lk(g_mtx);
        if (!g_on.load(std::memory_order_relaxed)) return false;
        if (!pixels || w == 0 || h == 0) {
            g_hud_now = -1;
            return true;
        }
        const VkExtent2D upright = present_up::rotated_extent(g_target.rotation, g_target.ext);
        if (!g_target.hud_pipe || x < 0 || y < 0 || w > upright.width || h > upright.height ||
            static_cast<uint32_t>(x) > upright.width - w || static_cast<uint32_t>(y) > upright.height - h || row < w * 4) {
            return false;
        }
        for (int i = 0; i < static_cast<int>(kHudSlots) && free < 0; ++i) {
            const bool used = i == g_hud_now || std::any_of(g_shots.begin(), g_shots.end(), [&](const Shot& s) { return s.hud == i; });
            if (!used) free = i;
        }
        if (free < 0) return false;
    }
    // Nobody but this function looks at a card that is neither the newest nor in a picture under way.
    HudCard& card = g_hud_cards[free];
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 4;
    if (card.buf.size < bytes) {
        if (card.buf.buffer != VK_NULL_HANDLE) g_vk->destroy_buffer(card.buf);
        card.buf = {};
        // Some more than now: the card grows and shrinks with its numbers.
        if (!g_vk->create_buffer(bytes + bytes / 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, card.buf) ||
            !card.buf.mapped) {
            if (card.buf.buffer != VK_NULL_HANDLE) g_vk->destroy_buffer(card.buf);
            card.buf = {};
            return false;
        }
        const VkDescriptorBufferInfo bi{card.buf.buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet = card.set;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        wr.pBufferInfo = &bi;
        vkUpdateDescriptorSets(g_vk->device(), 1, &wr, 0, nullptr);
    }
    auto* const to = static_cast<uint8_t*>(card.buf.mapped);
    for (uint32_t line = 0; line < h; ++line) std::memcpy(to + static_cast<size_t>(line) * w * 4, pixels + static_cast<size_t>(line) * row, w * 4);
    card.x = x;
    card.y = y;
    card.w = w;
    card.h = h;
    std::lock_guard lk(g_mtx);
    if (!g_on.load(std::memory_order_relaxed)) return false;
    g_hud_now = free;
    return true;
}

// What draw_hud needs. False: the video is made without the HUD (free_target takes what was made).
bool make_hud(Target& t) {
    const VkDevice dev = g_vk->device();
    VkAttachmentDescription ad{};
    ad.format = t.format;
    ad.samples = VK_SAMPLE_COUNT_1_BIT;
    ad.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ad.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ad.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ad.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    ad.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ad.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkRenderPassCreateInfo rpci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpci.attachmentCount = 1;
    rpci.pAttachments = &ad;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    if (vkCreateRenderPass(dev, &rpci, nullptr, &t.hud_pass) != VK_SUCCESS) return false;
    for (size_t i = 0; i < t.images.size(); ++i) {
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = t.images[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = t.format;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(dev, &vci, nullptr, &t.views[i]) != VK_SUCCESS) return false;
        VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fci.renderPass = t.hud_pass;
        fci.attachmentCount = 1;
        fci.pAttachments = &t.views[i];
        fci.width = t.ext.width;
        fci.height = t.ext.height;
        fci.layers = 1;
        if (vkCreateFramebuffer(dev, &fci, nullptr, &t.fbs[i]) != VK_SUCCESS) return false;
    }
    const VkDescriptorSetLayoutBinding bind{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 1;
    dl.pBindings = &bind;
    if (vkCreateDescriptorSetLayout(dev, &dl, nullptr, &t.hud_dsl) != VK_SUCCESS) return false;
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kHudSlots};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = kHudSlots;
    dp.poolSizeCount = 1;
    dp.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev, &dp, nullptr, &t.hud_pool) != VK_SUCCESS) return false;
    {
        std::lock_guard hud_lk(g_hud_mtx);
        for (HudCard& card : g_hud_cards) {
            VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            da.descriptorPool = t.hud_pool;
            da.descriptorSetCount = 1;
            da.pSetLayouts = &t.hud_dsl;
            if (vkAllocateDescriptorSets(dev, &da, &card.set) != VK_SUCCESS) return false;
        }
    }
    const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(HudPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &t.hud_dsl;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(dev, &pl, nullptr, &t.hud_layout) != VK_SUCCESS) return false;

    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    sm.codeSize = sizeof(present_up::kVs);
    sm.pCode = present_up::kVs;
    bool ok = vkCreateShaderModule(dev, &sm, nullptr, &vs) == VK_SUCCESS;
    sm.codeSize = sizeof(kHudFs);
    sm.pCode = kHudFs;
    ok = ok && vkCreateShaderModule(dev, &sm, nullptr, &fs) == VK_SUCCESS;
    if (ok) {
        const VkPipelineShaderStageCreateInfo st[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState ba{};
        ba.blendEnable = VK_TRUE;  // premultiplied
        ba.srcColorBlendFactor = ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.dstColorBlendFactor = ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
        ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &ba;
        const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        ds.dynamicStateCount = 2;
        ds.pDynamicStates = dyn;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 2;
        gp.pStages = st;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &ia;
        gp.pViewportState = &vp;
        gp.pRasterizationState = &rs;
        gp.pMultisampleState = &ms;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &ds;
        gp.layout = t.hud_layout;
        gp.renderPass = t.hud_pass;
        if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &t.hud_pipe) != VK_SUCCESS) {
            t.hud_pipe = VK_NULL_HANDLE;
            ok = false;
        }
    }
    if (vs) vkDestroyShaderModule(dev, vs, nullptr);
    if (fs) vkDestroyShaderModule(dev, fs, nullptr);
    return ok;
}

// The swapchain image about to be shown into the next free encoder image. The caller holds g_swapchain_op_mtx and the queue
// mutex, and the image belongs to the swapchain in use. `gpu_done`: the frame is finished on the GPU.
void copy_locked(uint32_t image_index, int64_t shown_ns, bool gpu_done) {
    std::unique_lock lk(g_mtx);
    if (!g_on.load(std::memory_order_relaxed) || image_index >= g_vk->swapchain_images().size()) return;
    if (g_free.empty()) {
        g_missed.fetch_add(1, std::memory_order_relaxed);
        g_missed_copying += g_shots.size();
        return;
    }
    const Target& t = g_target;
    const uint32_t i = g_free.front();
    const VkImage src = g_vk->swapchain_images()[image_index], dst = t.images[i];
    const VkExtent2D from = g_vk->swapchain_image_extent();
    const PicturePlace place = place_picture(from.width, from.height, t.ext.width, t.ext.height, ScreenFill::Fit);
    const VkCommandBuffer cmd = t.cmds[i];

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) return;  // starts it anew (the pool allows it)
    const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    auto change = [&](VkImage img, VkImageLayout a, VkImageLayout b, VkAccessFlags wrote, VkAccessFlags reads) {
        VkImageMemoryBarrier m{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        m.srcAccessMask = wrote;
        m.dstAccessMask = reads;
        m.oldLayout = a;
        m.newLayout = b;
        m.srcQueueFamilyIndex = m.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        m.image = img;
        m.subresourceRange = whole;
        return m;
    };
    const VkImageMemoryBarrier before[2] = {
        change(src, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               gpu_done ? 0 : VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        change(dst, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT)};
    // A finished frame needs no wait: with one the copy would hold up the next frame, which the GPU is working on already.
    vkCmdPipelineBarrier(cmd, gpu_done ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, before);
    if (place.w < t.ext.width || place.h < t.ext.height) {
        // The surface changed its shape since the recording began: black at the sides.
        const VkClearColorValue black{{0.0f, 0.0f, 0.0f, 1.0f}};
        vkCmdClearColorImage(cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &whole);
        const VkImageMemoryBarrier cleared = change(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &cleared);
    }
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[1] = {static_cast<int32_t>(from.width), static_cast<int32_t>(from.height), 1};
    b.dstOffsets[0] = {place.x, place.y, 0};
    b.dstOffsets[1] = {place.x + static_cast<int32_t>(place.w), place.y + static_cast<int32_t>(place.h), 1};
    if (((g_vk->swapchain_rotation() - t.rotation) & 3u) == 2) {  // the phone was turned over
        std::swap(b.dstOffsets[0].x, b.dstOffsets[1].x);
        std::swap(b.dstOffsets[0].y, b.dstOffsets[1].y);
    }
    vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                   place.w == from.width && place.h == from.height ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    const int hud = t.hud_pipe ? g_hud_now : -1;
    const VkImageMemoryBarrier after[2] = {
        change(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0, 0),
        change(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               hud >= 0 ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT,
               hud >= 0 ? VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0)};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 2,
                         after);
    if (hud >= 0) draw_hud(cmd, t, i, g_hud_cards[hud]);
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) return;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (vkQueueSubmit(g_vk->graphics_queue(), 1, &si, t.copied[i]) != VK_SUCCESS) return;
    g_free.erase(g_free.begin());
    g_shots.push_back({i, shown_ns, hud});
    g_frames.fetch_add(1, std::memory_order_relaxed);
    lk.unlock();
    g_cv.notify_one();
}

// The encoder's surface as a swapchain. Returns "" or why it cannot be.
std::string make_target(Target& t, ANativeWindow* window, VkFormat like) {
#ifdef __ANDROID__
    VkAndroidSurfaceCreateInfoKHR sci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    sci.window = window;
    if (vkCreateAndroidSurfaceKHR(g_vk->instance(), &sci, nullptr, &t.surface) != VK_SUCCESS) return "no Vulkan surface on the encoder";
#else
    (void)window;
    return "recording needs Android";
#endif
    const VkPhysicalDevice pd = g_vk->physical_device();
    VkBool32 can = VK_FALSE;
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceSupportKHR(pd, g_vk->graphics_queue_family(), t.surface, &can) != VK_SUCCESS || !can ||
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, t.surface, &caps) != VK_SUCCESS) {
        return "the driver cannot draw for the encoder";
    }
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return "the encoder's images take no copies";
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd, t.surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    if (n) vkGetPhysicalDeviceSurfaceFormatsKHR(pd, t.surface, &n, formats.data());
    const VkSurfaceFormatKHR* format = nullptr;
    for (const VkSurfaceFormatKHR& f : formats) {
        if (f.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) continue;
        if (f.format != VK_FORMAT_R8G8B8A8_UNORM && f.format != VK_FORMAT_B8G8R8A8_UNORM) continue;
        if (!format || f.format == like) format = &f;
    }
    if (!format) return "the encoder offers no 8-bit RGBA image";

    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = t.surface;
    // Some to fill while the encoder holds what it needs (Android adds those: the swapchain has more images than asked for).
    ci.minImageCount = std::min(caps.minImageCount + 3, kMaxImages);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    t.format = ci.imageFormat = format->format;
    ci.imageColorSpace = format->colorSpace;
    ci.imageExtent = t.ext;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ci.imageUsage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                                                                                         : caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                                                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    ci.clipped = VK_TRUE;
    const VkDevice dev = g_vk->device();
    if (vkCreateSwapchainKHR(dev, &ci, nullptr, &t.swapchain) != VK_SUCCESS) return "no swapchain on the encoder";
    vkGetSwapchainImagesKHR(dev, t.swapchain, &n, nullptr);
    if (n == 0 || n > kMaxImages) return "the encoder's surface has " + std::to_string(n) + " images";
    t.images.resize(n);
    vkGetSwapchainImagesKHR(dev, t.swapchain, &n, t.images.data());
    // Out of the n only as many as were asked for, but one, may be outside: the rest are the encoder's own.
    t.held_max = std::max(1u, std::min(ci.minImageCount - 1, n >= caps.minImageCount ? n - caps.minImageCount + 1 : 1));

    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = g_vk->graphics_queue_family();
    if (vkCreateCommandPool(dev, &pi, nullptr, &t.pool) != VK_SUCCESS) return "out of memory";
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = t.pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = n;
    if (vkAllocateCommandBuffers(dev, &ai, t.cmds) != VK_SUCCESS) return "out of memory";
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    for (uint32_t i = 0; i <= n; ++i) {
        if (vkCreateFence(dev, &fi, nullptr, i < n ? &t.copied[i] : &t.acquired) != VK_SUCCESS) return "out of memory";
    }
    MLR_LOGI(kTag, "Recorder: %u encoder images %ux%u (%u asked for), VkFormat %d, usage 0x%x, %u at once outside the encoder", n,
             t.ext.width, t.ext.height, ci.minImageCount, static_cast<int>(format->format), ci.imageUsage, t.held_max);
    if (!(ci.imageUsage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || !make_hud(t)) {
        MLR_LOGW(kTag, "Recorder: the HUD cannot be drawn into the encoder's images; the video goes without it");
    }
    return "";
}

void free_target(Target& t) {
    const VkDevice dev = g_vk->device();
    {
        std::lock_guard hud_lk(g_hud_mtx);
        for (HudCard& card : g_hud_cards) {
            if (card.buf.buffer != VK_NULL_HANDLE) g_vk->destroy_buffer(card.buf);
            card = HudCard{};
        }
    }
    if (t.hud_pipe) vkDestroyPipeline(dev, t.hud_pipe, nullptr);
    if (t.hud_layout) vkDestroyPipelineLayout(dev, t.hud_layout, nullptr);
    if (t.hud_pool) vkDestroyDescriptorPool(dev, t.hud_pool, nullptr);
    if (t.hud_dsl) vkDestroyDescriptorSetLayout(dev, t.hud_dsl, nullptr);
    for (VkFramebuffer f : t.fbs) {
        if (f) vkDestroyFramebuffer(dev, f, nullptr);
    }
    for (VkImageView v : t.views) {
        if (v) vkDestroyImageView(dev, v, nullptr);
    }
    if (t.hud_pass) vkDestroyRenderPass(dev, t.hud_pass, nullptr);
    for (VkFence f : t.copied) {
        if (f) vkDestroyFence(dev, f, nullptr);
    }
    if (t.acquired) vkDestroyFence(dev, t.acquired, nullptr);
    if (t.pool) vkDestroyCommandPool(dev, t.pool, nullptr);
    if (t.swapchain) vkDestroySwapchainKHR(dev, t.swapchain, nullptr);
    if (t.surface) vkDestroySurfaceKHR(g_vk->instance(), t.surface, nullptr);
    t = Target{};
}

// How long the pictures wait and where (the recorder's thread; logged at the end): a recording that leaves pictures out has
// either copies the GPU does not get to or an encoder that keeps its images.
struct Waits {
    int64_t copy_ns = 0, copy_max = 0, kept_ns = 0, kept_max = 0;
    uint64_t copies = 0, kept = 0;
    int64_t sent[kMaxImages]{};
} g_waits;

// Copies that are done go to the encoder, free images come back. Returns "" or why the recording ends.
std::string pump(uint32_t& held) {
    const VkDevice dev = g_vk->device();
    Target& t = g_target;
    Shot shot;
    bool waiting = false;
    {
        std::lock_guard lk(g_mtx);
        if (!g_shots.empty()) {
            shot = g_shots.front();
            waiting = true;
        }
    }
    bool moved = false;
    if (waiting) {
        const VkResult w = vkWaitForFences(dev, 1, &t.copied[shot.image], VK_TRUE, 10'000'000);
        if (w == VK_SUCCESS) {
            vkResetFences(dev, 1, &t.copied[shot.image]);
            VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            pi.swapchainCount = 1;
            pi.pSwapchains = &t.swapchain;
            pi.pImageIndices = &shot.image;
            int64_t from = 0, to = 0;
            VkResult r = VK_SUCCESS;
            {
                std::lock_guard qlock(g_vk->queue_mutex());
                from = mono_now_ns();
                r = vkQueuePresentKHR(g_vk->graphics_queue(), &pi);
                to = mono_now_ns();
            }
            if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return "the encoder took no more pictures";
            media::recorder::frame_sent(from, to, shot.shown_ns);
            g_waits.copy_ns += from - shot.shown_ns;
            g_waits.copy_max = std::max(g_waits.copy_max, from - shot.shown_ns);
            ++g_waits.copies;
            g_waits.sent[shot.image] = to;
            --held;
            moved = true;
            std::lock_guard lk(g_mtx);
            g_shots.pop_front();
        } else if (w != VK_TIMEOUT) {
            return "the GPU was lost";
        }
    }
    while (held < t.held_max) {
        uint32_t i = 0;
        const VkResult r = vkAcquireNextImageKHR(dev, t.swapchain, 0, VK_NULL_HANDLE, t.acquired, &i);
        if (r == VK_TIMEOUT || r == VK_NOT_READY) break;
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return "the encoder gave no more images";
        ++held;
        moved = true;
        if (vkWaitForFences(dev, 1, &t.acquired, VK_TRUE, 1'000'000'000) != VK_SUCCESS) return "the encoder kept its images";
        vkResetFences(dev, 1, &t.acquired);
        if (const int64_t sent = std::exchange(g_waits.sent[i], 0)) {
            const int64_t kept = mono_now_ns() - sent;
            g_waits.kept_ns += kept;
            g_waits.kept_max = std::max(g_waits.kept_max, kept);
            ++g_waits.kept;
        }
        std::lock_guard lk(g_mtx);
        g_free.push_back(i);
    }
    if (!moved) {
        // With every image here there is nothing to do before the next frame. Else the encoder is asked again, soon only
        // when the next frame would find no image (Android writes a line to its log for every time it has none).
        std::unique_lock lk(g_mtx);
        const int ms = held >= t.held_max ? 50 : g_free.empty() ? 3 : 8;
        g_cv.wait_for(lk, std::chrono::milliseconds(ms), [] { return g_stop || !g_shots.empty(); });
    }
    return "";
}

void thread_main(RecordOptions options) {
    pthread_setname_np(pthread_self(), "mlr-recorder");
    media::recorder::Format f;
    f.path = options.path;
    f.quality = options.quality;
    f.hevc = options.hevc;
    f.microphone = options.microphone;
    std::string why;
    VkFormat like = VK_FORMAT_UNDEFINED;
    Target t;
    {
        std::lock_guard slock(g_swapchain_op_mtx);
        const VkExtent2D e = g_vk->swapchain_image_extent();
        t.rotation = g_vk->swapchain_rotation();
        like = g_vk->swapchain_format();
        if (g_vk->swapchain() == VK_NULL_HANDLE || e.width == 0 || e.height == 0) {
            why = "the game shows no picture yet";
        } else if (g_vk->hdr_output_active()) {
            why = "HDR";  // the launcher has its own words for it
        } else if (!g_vk->swapchain_readable()) {
            why = "the screen's images cannot be read on this phone";
        } else {
            // Never larger than the picture is, even sides (an encoder's smallest step).
            const uint32_t side = std::min(e.width, e.height);
            const double k = options.short_side && options.short_side < side ? static_cast<double>(options.short_side) / side : 1.0;
            t.ext = {static_cast<uint32_t>(std::lround(e.width * k / 2.0)) * 2, static_cast<uint32_t>(std::lround(e.height * k / 2.0)) * 2};
        }
    }
    bool opened = false;
    if (why.empty()) {
        f.width = t.ext.width;
        f.height = t.ext.height;
        f.turn = static_cast<int>(((4 - t.rotation) & 3) * 90);
        f.fps = static_cast<uint32_t>(std::lround(1e9 / static_cast<double>(std::max<int64_t>(g_step_ns.load(), 4'000'000))));
        ANativeWindow* const window = media::recorder::open(f, &why);
        opened = window != nullptr;
        if (opened) why = make_target(t, window, like);
    }
    if (why.empty()) {
        {
            std::lock_guard lk(g_mtx);
            g_target = t;
            g_free.clear();
            g_shots.clear();
            g_hud_now = -1;
            g_missed_copying = 0;
            g_waits = Waits{};
            g_state.phase = RecordingState::kRecording;
            g_state.width = (t.rotation & 1) ? t.ext.height : t.ext.width;
            g_state.height = (t.rotation & 1) ? t.ext.width : t.ext.height;
        }
        g_frames = g_missed = 0;
        g_began_ns = mono_now_ns();
        uint32_t held = 0;
        why = pump(held);  // the first images, then the pacer may come
        g_on.store(true, std::memory_order_release);
        while (why.empty()) {
            {
                std::lock_guard lk(g_mtx);
                g_state.bytes = media::recorder::bytes_written();
                g_state.microphone = media::recorder::microphone_running();
                if (g_stop) break;
            }
            why = pump(held);
            if (why.empty()) why = media::recorder::failure();
        }
        {
            std::lock_guard lk(g_mtx);
            g_on.store(false, std::memory_order_release);
            g_state.phase = RecordingState::kSaving;
        }
        // The copies under way still belong to the file; the GPU has to be done with them in any case.
        for (int tries = 0; tries < 200; ++tries) {
            {
                std::lock_guard lk(g_mtx);
                if (g_shots.empty()) break;
            }
            const std::string end = pump(held);
            if (end.empty()) continue;
            if (why.empty()) why = end;
            break;
        }
        std::lock_guard lk(g_mtx);
        t = g_target;
        g_target = Target{};
        for (const Shot& s : g_shots) vkWaitForFences(g_vk->device(), 1, &t.copied[s.image], VK_TRUE, 1'000'000'000);
        g_shots.clear();
        g_free.clear();
    }
    bool saved = false;
    if (opened) {
        std::string file_why;
        saved = media::recorder::close(&file_why);  // before the swapchain goes: it may still hold pictures for the encoder
        if (why.empty()) why = file_why;
    }
    free_target(t);
    MLR_LOGI(kTag, "Recorder: %llu pictures copied, %llu left out (no free encoder image)%s%s",
             static_cast<unsigned long long>(g_frames.load()), static_cast<unsigned long long>(g_missed.load()),
             why.empty() ? "" : ", ended by: ", why.c_str());
    if (g_waits.copies && opened) {
        const double ms = 1e-6;
        const uint64_t missed = g_missed.load();
        uint64_t copying = 0;
        {
            std::lock_guard lk(g_mtx);
            copying = g_missed_copying;
        }
        MLR_LOGI(kTag, "Recorder waits: shown to copied by the GPU avg %.1f max %.1f ms | the encoder kept an image avg %.1f max "
                 "%.1f ms | at a picture left out %.1f images waited for the GPU",
                 static_cast<double>(g_waits.copy_ns) / static_cast<double>(g_waits.copies) * ms, static_cast<double>(g_waits.copy_max) * ms,
                 g_waits.kept ? static_cast<double>(g_waits.kept_ns) / static_cast<double>(g_waits.kept) * ms : 0.0,
                 static_cast<double>(g_waits.kept_max) * ms, missed ? static_cast<double>(copying) / static_cast<double>(missed) : 0.0);
    }
    {
        std::lock_guard lk(g_mtx);
        g_state.phase = RecordingState::kIdle;
        ++g_state.ended;
        g_state.saved = saved;
        g_state.error = why;
    }
    g_cv.notify_all();
}

}  // namespace recorder
