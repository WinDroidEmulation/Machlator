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
// does. What Android draws over the game (the on-screen controls, the panel, the HUD) is not in these images.

namespace recorder {

// All a surface can have (Android's BufferQueue). An encoder keeps many for itself: with the 16 allowed here at first no
// recording began on an Adreno 825 (c2.qti.avc.encoder, logs of 2026-12-19).
constexpr uint32_t kMaxImages = 64;

struct Shot {
    uint32_t image = 0;
    int64_t shown_ns = 0;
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
};

std::mutex g_mtx;  // after the queue mutex; everything below but the atomics
std::condition_variable g_cv;
Target g_target;               // written by the recorder's thread while g_on is false
std::vector<uint32_t> g_free;  // images the encoder gave back
std::deque<Shot> g_shots;      // being copied, in order
std::atomic<bool> g_on{false};
bool g_stop = false;
RecordingState g_state;
std::atomic<uint64_t> g_frames{0}, g_missed{0};
std::atomic<int64_t> g_began_ns{0};
std::atomic<int64_t> g_last_shown_ns{0}, g_step_ns{16'666'667};  // how far apart pictures are shown, smoothed

void note_shown(int64_t at) {
    const int64_t step = at - g_last_shown_ns.exchange(at, std::memory_order_relaxed);
    if (step <= 0 || step > 200'000'000) return;
    const int64_t s = g_step_ns.load(std::memory_order_relaxed);
    g_step_ns.store(s + (step - s) / 16, std::memory_order_relaxed);
}

// The swapchain image about to be shown into the next free encoder image. The caller holds g_swapchain_op_mtx and the queue
// mutex, and the image belongs to the swapchain in use. `gpu_done`: the frame is finished on the GPU.
void copy_locked(uint32_t image_index, int64_t shown_ns, bool gpu_done) {
    std::unique_lock lk(g_mtx);
    if (!g_on.load(std::memory_order_relaxed) || image_index >= g_vk->swapchain_images().size()) return;
    if (g_free.empty()) {
        g_missed.fetch_add(1, std::memory_order_relaxed);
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
    const VkImageMemoryBarrier after[2] = {
        change(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0, 0),
        change(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0)};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 2,
                         after);
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) return;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (vkQueueSubmit(g_vk->graphics_queue(), 1, &si, t.copied[i]) != VK_SUCCESS) return;
    g_free.erase(g_free.begin());
    g_shots.push_back({i, shown_ns});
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
    ci.imageFormat = format->format;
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
    return "";
}

void free_target(Target& t) {
    const VkDevice dev = g_vk->device();
    for (VkFence f : t.copied) {
        if (f) vkDestroyFence(dev, f, nullptr);
    }
    if (t.acquired) vkDestroyFence(dev, t.acquired, nullptr);
    if (t.pool) vkDestroyCommandPool(dev, t.pool, nullptr);
    if (t.swapchain) vkDestroySwapchainKHR(dev, t.swapchain, nullptr);
    if (t.surface) vkDestroySurfaceKHR(g_vk->instance(), t.surface, nullptr);
    t = Target{};
}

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
