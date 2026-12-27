//============================================================================
// Name        : VulkanDevice.cpp
// Author      : Duarte Peixinho
// Description : The device layer on Vulkan 1.3 - dynamic rendering, synchronization2, VMA; MoltenVK on the Mac.
//               The same frame as the WebGPU backend's (docs/device-design.md): a draw's data is a
//               slot in this frame's ring - persistently mapped here, written in place - bound at a
//               dynamic offset; a material's resources are one descriptor set made at load; pipelines
//               compile on worker threads into a pipeline cache and are never waited for by a draw.
//
// Conventions kept the same as WebGPU's, so one shader source means the same everywhere: clip space y
// up (a negative viewport height), depth 0..1, reversed Z as the renderer asks for it.
//============================================================================

#include <string>
#include <unordered_map>
#include <chrono>
#include <Pyros3D/Utils/Profiler/FrameProfiler.h>
#include <Pyros3D/Utils/TestSwitch/TestSwitch.h>
#include <Pyros3D/Rendering/Device/DisplayHdr.h>
#include <Pyros3D/Rendering/Device/RenderDevice.h>
#include <cstdlib>
// (CreateBuffer's first bytes: a submit of their own, not the frame's uploads - per thread, as buffers are made on several)
static thread_local bool uploadAtOnce = false;
// (the frame a test's capture is of: PYROS_SHOT_FRAME, else the 120th)
static inline uint64_t ShotFrame() { static const uint64_t f = getenv("PYROS_SHOT_FRAME") ? (uint64_t)atoll(getenv("PYROS_SHOT_FRAME")) : 120; return f; }
#include <Pyros3D/Rendering/Device/WritePng.h>
#include <volk.h>
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <Pyros3D/Utils/CrashHandler/CrashHandler.h>
#include <thread>
#include <vector>

// (memory taken from the system since the last frame shown: how much, how long it took - from any thread; said each frame,
// and at once where PYROS_VK_MEMORY_LOG is set)
static std::atomic<uint64_t> g_memoryTaken{ 0 }, g_memoryMicros{ 0 };
static VKAPI_ATTR VkResult VKAPI_CALL TimedAllocateMemory(VkDevice device, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks* callbacks, VkDeviceMemory* memory)
{
	const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
	const VkResult r = vkAllocateMemory(device, info, callbacks, memory);
	const uint64_t us = (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
	g_memoryTaken += info->allocationSize; g_memoryMicros += us;
	static const bool say = getenv("PYROS_VK_MEMORY_LOG") != nullptr;
	if (say) fprintf(stderr, "[vulkan] memory +%.1f MB, type %u, %.2f ms\n", info->allocationSize / 1048576.0, info->memoryTypeIndex, us / 1000.0);
	return r;
}
namespace p3d { namespace gfx {

	namespace {

		VkFormat ToVk(const Format f)
		{
			switch (f)
			{
			case Format::R8: return VK_FORMAT_R8_UNORM;
			case Format::RG8: return VK_FORMAT_R8G8_UNORM;
			case Format::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
			case Format::RGBA8_sRGB: return VK_FORMAT_R8G8B8A8_SRGB;
			case Format::BGRA8: return VK_FORMAT_B8G8R8A8_UNORM;
			case Format::BGRA8_sRGB: return VK_FORMAT_B8G8R8A8_SRGB;
			case Format::R16F: return VK_FORMAT_R16_SFLOAT;
			case Format::RG16F: return VK_FORMAT_R16G16_SFLOAT;
			case Format::RGBA16F: return VK_FORMAT_R16G16B16A16_SFLOAT;
			case Format::R32F: return VK_FORMAT_R32_SFLOAT;
			case Format::RG32F: return VK_FORMAT_R32G32_SFLOAT;
			case Format::RGBA32F: return VK_FORMAT_R32G32B32A32_SFLOAT;
			case Format::R11G11B10F: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
			case Format::RGB10A2: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
			case Format::R32U: return VK_FORMAT_R32_UINT;
			case Format::RG32U: return VK_FORMAT_R32G32_UINT;
			case Format::BC1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
			case Format::BC1_sRGB: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
			case Format::BC3: return VK_FORMAT_BC3_UNORM_BLOCK;
			case Format::BC3_sRGB: return VK_FORMAT_BC3_SRGB_BLOCK;
			case Format::BC4: return VK_FORMAT_BC4_UNORM_BLOCK;
			case Format::BC5: return VK_FORMAT_BC5_UNORM_BLOCK;
			case Format::BC6H: return VK_FORMAT_BC6H_UFLOAT_BLOCK;
			case Format::BC7: return VK_FORMAT_BC7_UNORM_BLOCK;
			case Format::BC7_sRGB: return VK_FORMAT_BC7_SRGB_BLOCK;
			case Format::D32F: return VK_FORMAT_D32_SFLOAT;
			case Format::D16: return VK_FORMAT_D16_UNORM;
			case Format::D24S8: return VK_FORMAT_D24_UNORM_S8_UINT;
			case Format::D32FS8: return VK_FORMAT_D32_SFLOAT_S8_UINT;
			default: return VK_FORMAT_UNDEFINED;
			}
		}
		bool IsDepth(const Format f) { return f == Format::D32F || f == Format::D16 || f == Format::D24S8 || f == Format::D32FS8; }
		uint32_t BlockBytes(const Format f, uint32_t &dim)
		{
			dim = 1;
			switch (f)
			{
			case Format::R8: return 1;
			case Format::RG8: case Format::R16F: return 2;
			case Format::RGBA16F: case Format::RG32F: case Format::RG32U: return 8;
			case Format::RGBA32F: return 16;
			case Format::BC1: case Format::BC1_sRGB: case Format::BC4: dim = 4; return 8;
			case Format::BC3: case Format::BC3_sRGB: case Format::BC5: case Format::BC6H: case Format::BC7: case Format::BC7_sRGB: dim = 4; return 16;
			default: return 4;
			}
		}
		VkCompareOp ToVk(const Compare c)
		{
			switch (c)
			{
			case Compare::Never: return VK_COMPARE_OP_NEVER;
			case Compare::Less: return VK_COMPARE_OP_LESS;
			case Compare::LessEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
			case Compare::Equal: return VK_COMPARE_OP_EQUAL;
			case Compare::Greater: return VK_COMPARE_OP_GREATER;
			case Compare::GreaterEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
			default: return VK_COMPARE_OP_ALWAYS;
			}
		}
		VkSamplerAddressMode ToVk(const Address a)
		{
			switch (a)
			{
			case Address::Clamp: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
			case Address::Border: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
			case Address::Mirror: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
			default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
			}
		}
		VkFormat VertexFormat(const Format f)
		{
			switch (f)
			{
			case Format::R32F: return VK_FORMAT_R32_SFLOAT;
			case Format::RG32F: return VK_FORMAT_R32G32_SFLOAT;
			case Format::RGB32F: return VK_FORMAT_R32G32B32_SFLOAT;
			case Format::RGBA32F: return VK_FORMAT_R32G32B32A32_SFLOAT;
			case Format::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
			case Format::RGBA16F: return VK_FORMAT_R16G16B16A16_SFLOAT;
			case Format::R32U: return VK_FORMAT_R32_UINT;
			default: return VK_FORMAT_R32G32B32_SFLOAT;     // (Unknown: three floats - as the WebGPU backend)
			}
		}

		template <typename T> struct Pool {
			// (a deque: what Get gave stays where it is when more are added - a vector moved them all, and an
			// upload that made its staging buffer wrote through a pointer to where the buffer had been)
			// (alive: an id removed is not there - Get gives nothing for it, and a second Remove of it is ignored: it was put on
			// the free list twice, and two new resources were then given the one id)
			std::deque<T> items; std::deque<bool> alive; std::vector<uint32_t> free; std::mutex m;
			uint32_t Add(const T &t)
			{
				std::lock_guard<std::mutex> l(m);
				if (!free.empty()) { uint32_t i = free.back(); free.pop_back(); items[i] = t; alive[i] = true; return i + 1; }
				items.push_back(t); alive.push_back(true); return (uint32_t)items.size();
			}
			T* Get(uint32_t id) { return (id && id <= items.size() && alive[id - 1]) ? &items[id - 1] : nullptr; }
			void Remove(uint32_t id)
			{
				std::lock_guard<std::mutex> l(m);
				if (id && id <= items.size() && alive[id - 1]) { items[id - 1] = T(); alive[id - 1] = false; free.push_back(id - 1); }
			}
		};

		struct BufferRec { VkBuffer buffer = VK_NULL_HANDLE; VmaAllocation alloc = nullptr; void* mapped = nullptr; uint64_t size = 0; };
		struct TextureRec {
			VkImage image = VK_NULL_HANDLE; VmaAllocation alloc = nullptr; VkImageView view = VK_NULL_HANDLE;
			TextureDesc desc; VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED; bool swapchain = false;
		};
		struct PipelineRec {
			std::atomic<int> state{ 0 };            // 0 compiling, 1 ready, 2 failed
			VkPipeline pipeline = VK_NULL_HANDLE; VkPipelineLayout layout = VK_NULL_HANDLE; VkDescriptorSetLayout material = VK_NULL_HANDLE;
			bool compute = false;
			bool rayScene = false;                 // (its shaders trace the frame's scene: set 2, the device's - BindingKind::RayScene)
			std::vector<BindingDesc> bindings;     // (what its group 1 holds - a bind group's buffers written as the kind said)
			std::string name;
		};

		const uint32_t kFrames = 2;
		const uint32_t kDrawDataSlot = 256;
		const uint64_t kDrawDataBytes = 8ull << 20;
		const uint32_t kTimedPasses = 192;     // (a frame's, every view's: a mirror's and a probe's before the picture's own)
		const uint32_t kSlotChunk = 64;

		class VulkanDevice;

		class VulkanCommandList : public CommandList {
		public:
			VulkanDevice* dev = nullptr;
			VkCommandBuffer cmd = VK_NULL_HANDLE;
			bool inPass = false, inCompute = false;
			PipelineRec* current = nullptr;
			bool skipping = true, skipDraw = false;
			uint32_t lDraws = 0, lSkipped = 0, lPipelines = 0, lBindGroups = 0, lDispatches = 0;
			uint64_t slotNext = 0, slotEnd = 0;
			int timedSlot = -1; bool counting = false; int countedPart = 0;
			std::string markedPass;     // (the pass whose parts are being timed: BeginMarker)
			std::string group;     // (whose passes: NewCommandList's name, before each one's in the timings)
			std::vector<uint32_t> attachments;      // textures this pass renders into (kept: their layout after)
			// What is bound in this list now: the same again is not sent to the driver. Most of a frame's binds were of what
			// was bound already - every draw set its mesh's buffers and its material's group, thousands a pass, each a call
			// into the driver. (A list is one command buffer, and these stay bound through its passes; a pipeline of another
			// layout, or the other bind point, forgets the group.)
			VkPipeline boundPipeline = VK_NULL_HANDLE; VkPipelineLayout boundLayout = VK_NULL_HANDLE; bool boundCompute = false;
			VkDescriptorSet boundGroup = VK_NULL_HANDLE; uint32_t boundGroupOffsets[8] = {}; uint32_t boundGroupOffsetCount = 0;
			VkBuffer boundVertex[8] = {}; VkDeviceSize boundVertexOffset[8] = {};
			VkBuffer boundIndex = VK_NULL_HANDLE; VkDeviceSize boundIndexOffset = 0; VkIndexType boundIndexType = VK_INDEX_TYPE_MAX_ENUM;
			void Barriers(const Barrier* b, uint32_t count) override;
			void BeginPass(const PassDesc &p) override;
			void EndPass() override;
			void SetViewport(float x, float y, float w, float h, float mn, float mx) override;
			void SetScissor(int32_t x, int32_t y, uint32_t w, uint32_t h) override { VkRect2D r = { { x, y }, { w, h } }; vkCmdSetScissor(cmd, 0, 1, &r); }
			void SetPipeline(Pipeline p) override;
			void DrawData(const void* data, uint32_t size) override;
			void SetBindGroup(BindGroup g, const uint32_t* dynamicOffsets, uint32_t dynamicCount) override;
			void SetVertexBuffer(uint32_t binding, Buffer b, uint64_t offset) override;
			void SetIndexBuffer(Buffer b, uint64_t offset, bool index32) override;
			void Draw(uint32_t v, uint32_t i, uint32_t fv, uint32_t fi) override;
			void DrawIndexed(uint32_t n, uint32_t i, uint32_t fi, int32_t vo, uint32_t fin) override;
			void DrawIndexedIndirect(Buffer args, uint64_t offset, uint32_t drawCount, Buffer count, uint64_t countOffset) override;
			void Dispatch(uint32_t x, uint32_t y, uint32_t z) override;
			void DispatchIndirect(Buffer args, uint64_t offset) override;
			void CopyBuffer(Buffer from, uint64_t fo, Buffer to, uint64_t too, uint64_t size) override;
			void CopyTexture(Texture from, Texture to) override;
			void CopyTextureToMip(Texture from, Texture to, uint32_t toMip) override;
			void Timestamp(QueryPool, uint32_t) override {}
			void BeginMarker(const char* name) override;
			void EndMarker() override {}
			bool Ready() const { return inPass && !skipping && !skipDraw; }
		};

		class VulkanDevice : public Device {
		public:
			VkInstance instance = VK_NULL_HANDLE; VkPhysicalDevice phys = VK_NULL_HANDLE; VkDevice device = VK_NULL_HANDLE;
			VkQueue queue = VK_NULL_HANDLE; uint32_t family = 0; VkSurfaceKHR surface = VK_NULL_HANDLE;
			VmaAllocator vma = nullptr;
			BufferRec shotBuffer; uint32_t shotW = 0, shotH = 0; bool shotWritten = false; std::string shotName;
			std::mutex shotMutex; std::string shotRequest;     // (RequestScreenshot: a game's own picture)     // (PYROS_SHOT)
			uint32_t stagedUploads = 0;     // (this frame's: Upload into memory the CPU cannot see)
			VkSwapchainKHR swapchain = VK_NULL_HANDLE; VkFormat swapFormat = VK_FORMAT_B8G8R8A8_SRGB; VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
			std::mutex shaderNamesMutex; std::unordered_map<VkShaderModule, std::string> shaderNames;
			bool naming = false;     // (VK_EXT_debug_utils on - with the validation layer: objects given their debug names)
			void Name(VkObjectType type, uint64_t handle, const char* name)
			{
				if (!naming || !name || !handle || !vkSetDebugUtilsObjectNameEXT) return;
				VkDebugUtilsObjectNameInfoEXT n = {}; n.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT; n.objectType = type; n.objectHandle = handle; n.pObjectName = name;
				vkSetDebugUtilsObjectNameEXT(device, &n);
			}
			bool colorSpaces = false, hdrOutput = false;     // (VK_EXT_swapchain_colorspace on; the swapchain half floats in extended linear sRGB)
			float OutputHeadroom() const override { return hdrOutput ? DisplayHeadroom() : 1.f; }
			std::vector<uint32_t> swapTextures; std::vector<VkSemaphore> renderDone;
			uint32_t width = 0, height = 0, imageIndex = 0; bool vsync = true, haveImage = false;
			bool swapchainStale = false;     // (the window's images out of date: made again before the next frame takes one)
			// (NVIDIA's checkpoints: each pass marked in the command stream, so a lost device says which pass it was in)
			bool nvCheckpoints = false; std::mutex checkpointMutex; std::set<std::string> checkpointNames;
			const char* CheckpointName(const char* n) { std::lock_guard<std::mutex> l(checkpointMutex); return checkpointNames.insert(n ? n : "pass").first->c_str(); }
			void Check(VkResult r, const char* where);
			Capabilities caps; float timestampPeriod = 1.f;
			Pool<BufferRec> buffers; Pool<TextureRec> textures; Pool<VkSampler> samplers; Pool<VkShaderModule> shaders;
			Pool<PipelineRec*> pipelines; Pool<VkDescriptorSet> groups;
			VkDescriptorSetLayout drawLayout = VK_NULL_HANDLE; VkDescriptorPool descPool = VK_NULL_HANDLE; VkDescriptorSet drawSet = VK_NULL_HANDLE;
			uint32_t drawRing = 0;
			VkPipelineCache pipelineCache = VK_NULL_HANDLE;
			struct Frame {
				// (a pool a list: lists are recorded on several threads at once, and a pool is one thread's)
				std::vector<VkCommandPool> pools; std::vector<VkCommandBuffer> cmds; uint32_t used = 0;
				VkFence fence = VK_NULL_HANDLE; VkSemaphore acquired = VK_NULL_HANDLE;
				VkQueryPool queries = VK_NULL_HANDLE; std::vector<std::string> names; bool timed = false;
				// (what was destroyed while this frame was recorded: freed once its fence says the GPU is done with it -
				// Vulkan, unlike Metal and WebGPU, keeps nothing alive for work in flight)
				std::vector<std::function<void()> > retire;
				// (its lists, submitted and closed, in order: given to the queue at once when the frame is presented or
				// ended - several submits a frame (views, then an editor's panels over them) wait on its image once,
				// signal its end once, and hold one fence)
				std::vector<VkCommandBuffer> pending;
				bool acquireWaited = false;     // (its image's acquire waited on already - by a submit before its end: a readback)
				// (the buffer uploads made while it was recorded: one list, ahead of its others - CloseUploads)
				VkCommandBuffer uploads = VK_NULL_HANDLE;
			} frames[kFrames];
			uint32_t frame = 0; uint64_t frameNumber = 0, frameBase = 0;
			std::atomic<uint64_t> frameCursor{ 0 };
			std::mutex recordMutex;
			std::vector<VulkanCommandList*> lists;
			// pipelines compile here, never on a frame
			std::vector<std::thread> workers; std::deque<std::function<void()> > jobs; std::mutex jobMutex; std::condition_variable jobCv; bool stopping = false;
			// profiling
			std::atomic<uint32_t> cDraws{ 0 }, cSkipped{ 0 }, cPipelines{ 0 }, cBindGroups{ 0 }, cDispatches{ 0 }, cFinished{ 0 }, cPending{ 0 }, cBuilt{ 0 };
			uint32_t cacheSavedAt = 0, cacheFrames = 0; std::string cachePath;
			std::thread cacheSaver; std::atomic<bool> cacheSaving{ false };     // (Present: the cache written out)
			FrameStats stats, gpuStats; std::mutex statsMutex, timingMutex;

			bool Init(const SurfaceSource &s);
			~VulkanDevice() override;
			const Capabilities &Caps() const override { return caps; }
			Format BackbufferFormat() const override
			{
				switch (swapFormat)
				{
				case VK_FORMAT_B8G8R8A8_UNORM: return Format::BGRA8;
				case VK_FORMAT_R8G8B8A8_UNORM: return Format::RGBA8;
				case VK_FORMAT_R8G8B8A8_SRGB: return Format::RGBA8_sRGB;
				case VK_FORMAT_R16G16B16A16_SFLOAT: return Format::RGBA16F;
				default: return Format::BGRA8_sRGB;
				}
			}
			Buffer CreateBuffer(const BufferDesc &d, const void* initial) override;
			Texture CreateTexture(const TextureDesc &d, const TextureData* data, uint32_t count) override;
			Sampler CreateSampler(const SamplerDesc &d) override;
			void Destroy(Buffer b) override;
			void Destroy(Texture t) override;
			bool Alive(Texture t) override { return t.id != 0 && textures.Get(t.id) != nullptr; }
			BindGroup CreateBindGroup(Pipeline layoutOf, const BindGroupEntry* e, uint32_t count) override;
			// Ray queries (VK_KHR_acceleration_structure + VK_KHR_ray_query, where the device has them): each geometry's own
			// structure (built at once, waited on), and each frame's scene over them, built by a command buffer that goes
			// ahead of the frame's lists in its submit - in set 2 of a pipeline that traces it (a set a frame in flight)
			struct RayGeometryRec { VkAccelerationStructureKHR as = VK_NULL_HANDLE; BufferRec storage; VkDeviceAddress address = 0; };
			Pool<RayGeometryRec> rayGeometries;
			VkDescriptorSetLayout rtLayout = VK_NULL_HANDLE; VkDescriptorPool rtPool = VK_NULL_HANDLE; VkCommandPool rtCmdPool = VK_NULL_HANDLE;
			VkDescriptorSet rtSets[kFrames] = {}; VkCommandBuffer rtCmds[kFrames] = {};
			VkAccelerationStructureKHR rtScenes[kFrames] = {}; BufferRec rtSceneStorage[kFrames], rtInstances[kFrames], rtScratch[kFrames];
			uint64_t rtBuiltOn[kFrames] = {}; bool rtQueued[kFrames] = {};
			uint64_t rtScratchAlign = 256;
			RayGeometry rayNothing;
			bool RtBuffer(BufferRec &out, VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible, VkDeviceAddress* address);
			void RtFree(BufferRec &b) { if (b.buffer) vmaDestroyBuffer(vma, b.buffer, b.alloc); b = BufferRec(); }
			RayGeometry CreateRayGeometry(const float* positions, uint32_t vertexCount, uint32_t strideFloats, const uint32_t* indices, uint32_t indexCount) override;
			void Destroy(RayGeometry g) override;
			void SetRayScene(const RayInstance* instances, uint32_t count) override;
			// (what SetRayScene was given - by the thread preparing a frame, maybe while the render thread records the one before -
			// and the scene built from it on the recording thread, in the slot of the frame being recorded, when a pipeline that
			// traces binds it: built from the preparing thread, it reset the slot's command buffer and rewrote its instances
			// while the GPU still had them - a scene loaded again, a device lost)
			std::mutex rtPendingMutex; std::vector<RayInstance> rtPending;
			void BuildRayScene();     // (recordMutex held)
			// (freed once the frames recorded with it are done, as a buffer is: MoltenVK encodes a list when it is submitted -
			// at the frame's end, after a group let go mid-frame - and the GPU may still be reading it)
			void Destroy(BindGroup g) override
			{
				if (VkDescriptorSet* s = groups.Get(g.id))
				{
					const VkDescriptorSet set = *s;
					frames[frame].retire.push_back([this, set] { VkDescriptorSet d = set; vkFreeDescriptorSets(device, descPool, 1, &d); });
					groups.Remove(g.id);
				}
			}
			BindlessIndex Index(Texture, Sampler) override { return kNoIndex; }
			BindlessIndex Index(Buffer) override { return kNoIndex; }
			void* Map(Buffer b, uint64_t &offsetOut, uint64_t) override { BufferRec* r = buffers.Get(b.id); offsetOut = 0; return r ? r->mapped : nullptr; }
			void Upload(Buffer to, uint64_t offset, const void* data, uint64_t size) override;
			void Upload(Texture to, const TextureData* data, uint32_t count) override;
			Shader CreateShader(const ShaderDesc &d) override;
			Pipeline CreatePipeline(const GraphicsPipelineDesc &d) override;
			Pipeline CreatePipeline(const ComputePipelineDesc &d) override;
			bool PipelineReady(Pipeline p) const override;
			void SavePipelineCache(const std::string &path) override;
			bool frameOpen = false;     // (begun and not yet presented)
			bool uploadsOpen = false;     // (recordMutex's: the frame takes uploads into its list - from BeginFrame to its last submit)
			void BeginFrame() override;
			CommandList* NewCommandList(const char* name) override;
			void Submit(CommandList* const* l, uint32_t count) override;
			Texture AcquireBackbuffer() override;
			void Present() override;
			void PacePresent();
			void SetFramePacing(const bool on) override { pacing = on; }
			void HostWaits(bool on) override { hostWaits.store(on, std::memory_order_relaxed); }
			std::atomic<bool> hostWaits{ false };
			std::atomic<bool> pacing{ false };
			double paceGpuMs = 0.0, paceLeadMs = 0.0, waitedAtShown = 0.0;     // (the GPU's frame, and the processor's from a frame shown to the next handed over: PacePresent)
			std::chrono::steady_clock::time_point lastReady, lastShown; double paceMs = 0.0, lastGap = 0.0;
			void ResizeSurface(uint32_t w, uint32_t h) override { if (w == width && h == height) return; width = w; height = h; vkDeviceWaitIdle(device); CreateSwapchain(); }
			void SetVSync(bool on) override { if (on == vsync) return; vsync = on; vkDeviceWaitIdle(device); CreateSwapchain(); }
			bool VSync() const override { return vsync; }
			bool RequestScreenshot(const std::string &path) override { std::lock_guard<std::mutex> lk(shotMutex); shotRequest = path; return true; }
			void EndFrame() override { Flush(); }
			double GpuMilliseconds(QueryPool, uint32_t, uint32_t) override { return 0.0; }
			const FrameStats &LastFrameStats() override;
			VkCommandBuffer FrameCommandBuffer();     // (a primary from this frame's pools, begun; recordMutex held)
			void CloseUploads(Frame &f);     // (the frame's uploads ended, put ahead of its lists; recordMutex held)
			void Flush();
			void SubmitPending();     // (the frame's lists so far to the queue - not its end: a readback reads what they drew)
			bool ReadTexture(Texture t, std::vector<uint8_t> &out) override;
			bool ReadTextures(const Texture* ts, const uint32_t count, std::vector<std::vector<uint8_t> > &out) override;
			uint64_t ReadTexturesLater(const Texture* ts, const uint32_t count) override;
			bool ReadTexturesDone(const uint64_t ticket, std::vector<std::vector<uint8_t> > &out) override;
			// (reads not waited for: their command buffer's pool, its fence, and the buffers they copy into)
			struct LaterStaging { VkBuffer buffer = VK_NULL_HANDLE; VmaAllocation alloc = VK_NULL_HANDLE; VmaAllocationInfo info = {}; size_t size = 0; };
			struct LaterRead { VkCommandPool pool = VK_NULL_HANDLE; VkFence fence = VK_NULL_HANDLE; std::vector<LaterStaging> staging; };
			std::map<uint64_t, LaterRead> vkLater;

			bool CreateSwapchain();
			VkDescriptorSetLayout MaterialLayout(const std::vector<BindingDesc> &m);
			void Transition(VkCommandBuffer cmd, TextureRec &t, VkImageLayout to);
			void OneShot(const std::function<void(VkCommandBuffer)> &f);
			// (the same, not waited for: queued behind what was submitted before it - its barriers order it after that - and
			// `done` run, its pool and fence freed, once its fence is seen signalled; ReapShots looks, at each Present)
			struct LaterShot { VkCommandPool pool = VK_NULL_HANDLE; VkFence fence = VK_NULL_HANDLE; std::function<void()> done; };
			std::vector<LaterShot> laterShots;
			std::mutex laterShotsMutex;
			void OneShotLater(const std::function<void(VkCommandBuffer)> &f, const std::function<void()> &done);
			void ReapShots(const bool wait);
			void Job(std::function<void()> f) { { std::lock_guard<std::mutex> l(jobMutex); jobs.push_back(std::move(f)); } jobCv.notify_one(); }
			int TimedPass(const char* name);
			VkQueryPool overdraw = VK_NULL_HANDLE; bool preciseQueries = false;     // (PYROS_OVERDRAW)
			bool drawsInOrder = true;     // (its passes' parts can be timed: BeginMarker)
		};

		// ---------------------------------------------------------------- layouts
		void LayoutStage(VkImageLayout l, VkPipelineStageFlags2 &stage, VkAccessFlags2 &access)
		{
			switch (l)
			{
			case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL: stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT; access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT; break;
			case VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL: case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
				stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT; access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT; break;
			case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: case VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL: stage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT; break;
			case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL: stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT; access = VK_ACCESS_2_TRANSFER_WRITE_BIT; break;
			case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT; access = VK_ACCESS_2_TRANSFER_READ_BIT; break;
			case VK_IMAGE_LAYOUT_GENERAL: stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; access = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT; break;
			case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR: stage = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT; access = 0; break;
			default: stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT; access = 0; break;
			}
		}
		void VulkanDevice::Transition(VkCommandBuffer cmd, TextureRec &t, VkImageLayout to)
		{
			// (a layout that is written in, asked for again - a storage image from one dispatch to the next, a target
			// drawn on by a second pass: no change of layout, but the writes before still waited on; read-only ones are not)
			static const bool syncOff = getenv("PYROS_VK_SYNC") && getenv("PYROS_VK_SYNC")[0] == '0';     // (to measure: the old way, unsafe)
			if (t.layout == to && (syncOff || (to != VK_IMAGE_LAYOUT_GENERAL && to != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && to != VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL))) return;
			VkImageMemoryBarrier2 b = {}; b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
			LayoutStage(t.layout, b.srcStageMask, b.srcAccessMask);
			// (out of presenting, or a swapchain image's first use: after the stage its acquire's semaphore is waited at -
			// from the top of the pipe it was not, and the picture could be written while still being shown)
			if (t.layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR || t.layout == VK_IMAGE_LAYOUT_UNDEFINED) b.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
			LayoutStage(to, b.dstStageMask, b.dstAccessMask);
			b.oldLayout = t.layout; b.newLayout = to; b.image = t.image;
			b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.subresourceRange.aspectMask = IsDepth(t.desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
			b.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS; b.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
			VkDependencyInfo d = {}; d.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO; d.imageMemoryBarrierCount = 1; d.pImageMemoryBarriers = &b;
			vkCmdPipelineBarrier2(cmd, &d);
			t.layout = to;
		}

		// ---------------------------------------------------------------- the list
		namespace
		{
			// (what an access is, as a buffer's: the stages and the memory access it waits on or makes wait)
			void BufferAccess(const Access a, VkPipelineStageFlags2 &stage, VkAccessFlags2 &access)
			{
				switch (a)
				{
				case Access::ShaderRead:  stage |= VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; access |= VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_UNIFORM_READ_BIT; break;
				case Access::ShaderWrite: stage |= VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; access |= VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT; break;
				case Access::Indirect:    stage |= VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT; access |= VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT; break;
				case Access::VertexIndex: stage |= VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT; access |= VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT; break;
				case Access::CopySrc:     stage |= VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; access |= VK_ACCESS_2_TRANSFER_READ_BIT; break;
				case Access::CopyDst:     stage |= VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; access |= VK_ACCESS_2_TRANSFER_WRITE_BIT; break;
				default:                  stage |= VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; access |= VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT; break;
				}
			}
		}
		void VulkanCommandList::Barriers(const Barrier* b, uint32_t count)
		{
			// The buffers' barriers: one memory barrier for them all. They were left out - only textures were
			// transitioned - so a compute pass's output was read by the next pass, or by an indirect draw, while it was
			// still being written: Metal (MoltenVK) runs one dispatch after another anyway, NVIDIA does not (the smoke's
			// simulation read half-written cells, black; indirect draws read arguments not yet written)
			VkPipelineStageFlags2 srcStage = 0, dstStage = 0; VkAccessFlags2 srcAccess = 0, dstAccess = 0;
			for (uint32_t i = 0; i < count; i++)
				if (b[i].buffer.id && !dev->textures.Get(b[i].texture.id))
				{
					BufferAccess(b[i].from == Access::Undefined ? Access::ShaderWrite : b[i].from, srcStage, srcAccess);
					BufferAccess(b[i].to == Access::Undefined ? Access::ShaderRead : b[i].to, dstStage, dstAccess);
				}
			static const bool syncOff = getenv("PYROS_VK_SYNC") && getenv("PYROS_VK_SYNC")[0] == '0';
			if (syncOff) srcStage = 0;
			if (srcStage && inPass)
			{
				static bool said = false;
				if (!said) { said = true; fprintf(stderr, "Vulkan: a buffer barrier inside a pass - left out (it belongs before the pass)\n"); }
				srcStage = 0;
			}
			if (srcStage)
			{
				// (writes made available whatever stage made them: a write is never only what the caller said)
				srcAccess |= VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
				srcStage |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
				VkMemoryBarrier2 mb = {}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
				mb.srcStageMask = srcStage; mb.srcAccessMask = srcAccess; mb.dstStageMask = dstStage; mb.dstAccessMask = dstAccess;
				VkDependencyInfo di = {}; di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO; di.memoryBarrierCount = 1; di.pMemoryBarriers = &mb;
				vkCmdPipelineBarrier2(cmd, &di);
			}
			for (uint32_t i = 0; i < count; i++)
				if (TextureRec* t = dev->textures.Get(b[i].texture.id))
				{
					VkImageLayout to = b[i].to == Access::ShaderRead ? (IsDepth(t->desc.format) ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
						: b[i].to == Access::ShaderWrite ? VK_IMAGE_LAYOUT_GENERAL : b[i].to == Access::CopySrc ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
						: b[i].to == Access::CopyDst ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : b[i].to == Access::Present ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : t->layout;
					dev->Transition(cmd, *t, to);
				}
		}
		void VulkanCommandList::BeginMarker(const char* name)
		{
			// (a pass's parts timed apart too, from one marker to the next - "Scene(lit)" -, where the GPU draws in order: not
			// Apple's, which sorts a whole pass's triangles before it lights any)
			if (inPass && timedSlot >= 0 && name && dev->drawsInOrder)
			{
				VulkanDevice::Frame &f = dev->frames[dev->frame];
				if (markedPass.empty()) markedPass = f.names[timedSlot];
				const int next = dev->TimedPass((markedPass + "(" + name + ")").c_str());
				if (next >= 0)
				{
					vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.queries, timedSlot * 2 + 1);
					vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.queries, next * 2);
					timedSlot = next;
				}
			}
			// (PYROS_OVERDRAW: a pass's parts counted apart, from one marker to the next)
			if (counting && inPass && countedPart < 7)
			{
				vkCmdEndQuery(cmd, dev->overdraw, dev->frame * 8 + countedPart); countedPart++;
				vkCmdBeginQuery(cmd, dev->overdraw, dev->frame * 8 + countedPart, dev->preciseQueries ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
			}
			 if (dev->nvCheckpoints) vkCmdSetCheckpointNV(cmd, dev->CheckpointName(name)); }
		void VulkanCommandList::BeginPass(const PassDesc &p)
		{
			EndPass();
			VkRenderingAttachmentInfo colors[8] = {};
			uint32_t w = p.width, h = p.height;
			attachments.clear();
			for (uint32_t i = 0; i < p.colorCount; i++)
			{
				TextureRec* t = dev->textures.Get(p.colors[i].texture.id);
				if (!t) continue;
				dev->Transition(cmd, *t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
				attachments.push_back(p.colors[i].texture.id);
				colors[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
				colors[i].imageView = t->view; colors[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
				colors[i].loadOp = p.colors[i].load == Load::Keep ? VK_ATTACHMENT_LOAD_OP_LOAD : p.colors[i].load == Load::Clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
				colors[i].storeOp = p.colors[i].store == StoreOp::DontCare ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
				memcpy(colors[i].clearValue.color.float32, p.colors[i].clear, 16);
				// (a multisampled target resolved into its single-sampled texture at the pass's end - the average)
				if (TextureRec* r = dev->textures.Get(p.colors[i].resolve.id))
				{
					dev->Transition(cmd, *r, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
					colors[i].resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
					colors[i].resolveImageView = r->view; colors[i].resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
				}
				if (!w) { w = t->desc.width; h = t->desc.height; }
			}
			VkRenderingAttachmentInfo depth = {};
			TextureRec* d = dev->textures.Get(p.depth.texture.id);
			if (d)
			{
				dev->Transition(cmd, *d, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
				depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
				depth.imageView = d->view; depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
				depth.loadOp = p.depth.load == Load::Keep ? VK_ATTACHMENT_LOAD_OP_LOAD : p.depth.load == Load::Clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
				depth.storeOp = p.depth.store == StoreOp::DontCare ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
				depth.clearValue.depthStencil.depth = p.depth.clear;
				if (!w) { w = d->desc.width; h = d->desc.height; }
			}
			timedSlot = dev->TimedPass(group.empty() ? p.debugName : (group + "/" + (p.debugName ? p.debugName : "pass")).c_str());
			if (dev->nvCheckpoints) vkCmdSetCheckpointNV(cmd, dev->CheckpointName(p.debugName));
			VulkanDevice::Frame &f = dev->frames[dev->frame];
			// (once all before it is done: what is between two passes - compute, copies - shows as the time between them)
			if (timedSlot >= 0) vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.queries, timedSlot * 2);
			VkRenderingInfo ri = {}; ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
			ri.renderArea = { { 0, 0 }, { w, h } }; ri.layerCount = 1;
			ri.colorAttachmentCount = p.colorCount; ri.pColorAttachments = colors;
			ri.pDepthAttachment = d ? &depth : nullptr;
			// (PYROS_OVERDRAW=<pass>: how many pixels pass that pass's depth test - lit - against how many it has, every 100 frames)
			static const char* counted = getenv("PYROS_OVERDRAW");
			if (counted && group.empty() && p.debugName && strcmp(counted, p.debugName) == 0)
			{
				if (!dev->overdraw) { VkQueryPoolCreateInfo q = {}; q.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO; q.queryType = VK_QUERY_TYPE_OCCLUSION; q.queryCount = kFrames * 8; vkCreateQueryPool(dev->device, &q, nullptr, &dev->overdraw); }
				else
				{
					uint64_t passed[16] = {};
					if (dev->frameNumber % 100 == 0 && vkGetQueryPoolResults(dev->device, dev->overdraw, dev->frame * 8, 8, sizeof(passed), passed, 16, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) >= VK_SUCCESS)
					{
						fprintf(stderr, "[overdraw] %s:", counted);
						for (int part = 0; part < 8; part++) if (passed[part * 2 + 1]) fprintf(stderr, " %.2f", (double)passed[part * 2] / ((double)w * h));
						fprintf(stderr, " times over (its parts, as its markers have them)\n");
					}
				}
				vkCmdResetQueryPool(cmd, dev->overdraw, dev->frame * 8, 8);
				countedPart = 0;
				counting = true;
			}
			vkCmdBeginRendering(cmd, &ri);
			if (counting) vkCmdBeginQuery(cmd, dev->overdraw, dev->frame * 8, dev->preciseQueries ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
			inPass = true; skipping = true; current = nullptr;
			SetViewport(0.f, 0.f, (float)w, (float)h, 0.f, 1.f);
			SetScissor(0, 0, w, h);
		}
		void VulkanCommandList::EndPass()
		{
			if (inPass)
			{
				if (counting) { vkCmdEndQuery(cmd, dev->overdraw, dev->frame * 8 + countedPart); counting = false; }
				vkCmdEndRendering(cmd);
				if (timedSlot >= 0) vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, dev->frames[dev->frame].queries, timedSlot * 2 + 1);
				timedSlot = -1; markedPass.clear(); inPass = false;
			}
			inCompute = false;
		}
		void VulkanCommandList::SetViewport(float x, float y, float w, float h, float mn, float mx)
		{
			// (clip space y up, as WebGPU's: the viewport turned over)
			VkViewport v = { x, y + h, w, -h, mn, mx };
			vkCmdSetViewport(cmd, 0, 1, &v);
		}
		void VulkanCommandList::SetPipeline(Pipeline p)
		{
			PipelineRec** r = dev->pipelines.Get(p.id);
			current = r ? *r : nullptr;
			skipping = !current || current->state.load() != 1;
			if (skipping) return;
			if (current->compute != boundCompute || current->layout != boundLayout) boundGroup = VK_NULL_HANDLE;     // (its group: bound again)
			if (current->pipeline == boundPipeline && current->compute == boundCompute && !current->rayScene) return;
			vkCmdBindPipeline(cmd, current->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, current->pipeline);
			boundPipeline = current->pipeline; boundLayout = current->layout; boundCompute = current->compute;
			lPipelines++;
			// (the frame's scene, where it traces it - one built this frame, else an empty one: never an unwritten set)
			if (current->rayScene)
			{
				if (dev->rtBuiltOn[dev->frame] != dev->frameNumber || !dev->rtScenes[dev->frame])
				{
					if (!dev->rayNothing) { const float p[9] = { 0.f, -1e7f, 0.f, 1.f, -1e7f, 0.f, 0.f, -1e7f, 1.f }; const uint32_t ix[3] = { 0, 1, 2 }; dev->rayNothing = dev->CreateRayGeometry(p, 3, 3, ix, 3); }
					std::lock_guard<std::mutex> lk(dev->recordMutex);
					if (dev->rtBuiltOn[dev->frame] != dev->frameNumber || !dev->rtScenes[dev->frame]) dev->BuildRayScene();
				}
				if (dev->rtScenes[dev->frame])
					vkCmdBindDescriptorSets(cmd, current->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, current->layout, 2, 1, &dev->rtSets[dev->frame], 0, nullptr);
			}
		}
		void VulkanCommandList::DrawData(const void* data, uint32_t size)
		{
			if (skipping || !size) return;
			if (slotNext == slotEnd) { slotNext = dev->frameCursor.fetch_add(kDrawDataSlot * kSlotChunk); slotEnd = slotNext + kDrawDataSlot * kSlotChunk; }
			const uint64_t at = slotNext; slotNext += kDrawDataSlot;      // (64 slots taken at once: threads do not meet on the cursor every draw)
			if (at + kDrawDataSlot > kDrawDataBytes) { skipDraw = true; return; }
			BufferRec* ring = dev->buffers.Get(dev->drawRing);
			memcpy((uint8_t*)ring->mapped + dev->frameBase + at, data, size < kDrawDataSlot ? size : kDrawDataSlot);      // (written in place: the ring is mapped)
			const uint32_t offset = (uint32_t)(dev->frameBase + at);
			vkCmdBindDescriptorSets(cmd, current->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, current->layout, 0, 1, &dev->drawSet, 1, &offset);
			skipDraw = false;
		}
		void VulkanCommandList::SetBindGroup(BindGroup g, const uint32_t* dynamicOffsets, uint32_t dynamicCount)
		{
			VkDescriptorSet* s = dev->groups.Get(g.id);
			// (a group let go and bound still is the caller's bug: said - once - and the draw goes without it)
			if (!s && g.id) { static bool said = false; if (!said) { said = true; fprintf(stderr, "Vulkan: bind group %u bound after it was let go (pipeline '%s')\n", g.id, current ? current->name.c_str() : "?"); } }
			if (!s || skipping) return;
			if (*s == boundGroup && dynamicCount == boundGroupOffsetCount && (dynamicCount == 0 || memcmp(dynamicOffsets, boundGroupOffsets, dynamicCount * 4) == 0)) return;
			vkCmdBindDescriptorSets(cmd, current->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, current->layout, 1, 1, s, dynamicCount, dynamicOffsets);
			if (dynamicCount <= 8) { boundGroup = *s; boundGroupOffsetCount = dynamicCount; if (dynamicCount) memcpy(boundGroupOffsets, dynamicOffsets, dynamicCount * 4); }
			else boundGroup = VK_NULL_HANDLE;
			lBindGroups++;
		}
		void VulkanCommandList::SetVertexBuffer(uint32_t binding, Buffer b, uint64_t offset)
		{
			BufferRec* r = dev->buffers.Get(b.id);
			if (!r) return;
			if (binding < 8 && boundVertex[binding] == r->buffer && boundVertexOffset[binding] == offset) return;
			VkDeviceSize o = offset; vkCmdBindVertexBuffers(cmd, binding, 1, &r->buffer, &o);
			if (binding < 8) { boundVertex[binding] = r->buffer; boundVertexOffset[binding] = offset; }
		}
		void VulkanCommandList::SetIndexBuffer(Buffer b, uint64_t offset, bool index32)
		{
			BufferRec* r = dev->buffers.Get(b.id);
			if (!r) return;
			const VkIndexType type = index32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
			if (boundIndex == r->buffer && boundIndexOffset == offset && boundIndexType == type) return;
			vkCmdBindIndexBuffer(cmd, r->buffer, offset, type);
			boundIndex = r->buffer; boundIndexOffset = offset; boundIndexType = type;
		}
		void VulkanCommandList::Draw(uint32_t v, uint32_t i, uint32_t fv, uint32_t fi)
		{
			if (!Ready()) { lSkipped++; return; }
			vkCmdDraw(cmd, v, i, fv, fi); lDraws++;
		}
		void VulkanCommandList::DrawIndexed(uint32_t n, uint32_t i, uint32_t fi, int32_t vo, uint32_t fin)
		{
			if (!Ready()) { lSkipped++; return; }
			vkCmdDrawIndexed(cmd, n, i, fi, vo, fin); lDraws++;
		}
		void VulkanCommandList::DrawIndexedIndirect(Buffer args, uint64_t offset, uint32_t drawCount, Buffer count, uint64_t countOffset)
		{
			BufferRec* a = dev->buffers.Get(args.id); BufferRec* c = dev->buffers.Get(count.id);
			if (!Ready() || !a) return;
			if (c && dev->caps.indirectCount) vkCmdDrawIndexedIndirectCount(cmd, a->buffer, offset, c->buffer, countOffset, drawCount, 20);
			else vkCmdDrawIndexedIndirect(cmd, a->buffer, offset, drawCount, 20);
			lDraws += drawCount;
		}
		void VulkanCommandList::Dispatch(uint32_t x, uint32_t y, uint32_t z)
		{
			if (inPass) EndPass();
			if (skipping) return;
			vkCmdDispatch(cmd, x, y, z); lDispatches++;
		}
		void VulkanCommandList::DispatchIndirect(Buffer args, uint64_t offset)
		{
			BufferRec* a = dev->buffers.Get(args.id);
			if (inPass) EndPass();
			if (!skipping && a) vkCmdDispatchIndirect(cmd, a->buffer, offset);
		}
		void VulkanCommandList::CopyBuffer(Buffer from, uint64_t fo, Buffer to, uint64_t too, uint64_t size)
		{
			BufferRec* a = dev->buffers.Get(from.id); BufferRec* b = dev->buffers.Get(to.id);
			if (inPass) EndPass();
			if (a && b) { VkBufferCopy c = { fo, too, size }; vkCmdCopyBuffer(cmd, a->buffer, b->buffer, 1, &c); }
		}
		void VulkanCommandList::CopyTexture(Texture from, Texture to)
		{
			TextureRec* a = dev->textures.Get(from.id); TextureRec* b = dev->textures.Get(to.id);
			if (inPass) EndPass();
			if (!a || !b) return;
			dev->Transition(cmd, *a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); dev->Transition(cmd, *b, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
			VkImageCopy c = {}; c.srcSubresource.aspectMask = c.dstSubresource.aspectMask = IsDepth(a->desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
			c.srcSubresource.layerCount = c.dstSubresource.layerCount = 1; c.extent = { a->desc.width, a->desc.height, 1 };
			vkCmdCopyImage(cmd, a->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
		}
		void VulkanCommandList::CopyTextureToMip(Texture from, Texture to, uint32_t toMip)
		{
			TextureRec* a = dev->textures.Get(from.id); TextureRec* b = dev->textures.Get(to.id);
			if (inPass) EndPass();
			if (!a || !b || toMip >= b->desc.mips) return;
			// (the whole image to TRANSFER_DST - every mip: the layouts are tracked a texture, not a mip)
			dev->Transition(cmd, *a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); dev->Transition(cmd, *b, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
			VkImageCopy c = {}; c.srcSubresource.aspectMask = c.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			c.srcSubresource.layerCount = c.dstSubresource.layerCount = 1; c.dstSubresource.mipLevel = toMip;
			c.extent = { std::min(a->desc.width, std::max(1u, b->desc.width >> toMip)), std::min(a->desc.height, std::max(1u, b->desc.height >> toMip)), 1 };
			vkCmdCopyImage(cmd, a->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
		}

		// ---------------------------------------------------------------- the device
		bool VulkanDevice::Init(const SurfaceSource &s)
		{
#if defined(__APPLE__)
			// (MoltenVK: resources bound one by one, not through Metal argument buffers - with them, Apple's shader
			// compiler service crashes building the lit surface's pipeline (XPC_ERROR_CONNECTION_INTERRUPTED) and every
			// mesh drawn with it goes missing; a surface binds ~25 resources, well within Metal's direct limits. Read
			// when MoltenVK starts: set before the loader, and only where the user has not set it)
			setenv("MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS", "0", 0);
#endif
#ifdef _WIN32
			// (RivaTuner's overlay - MSI Afterburner's - hooks Vulkan through an implicit layer, and its hook crashed the
			// game inside the driver at present: told to stay out before the loader looks for layers. The loader skips
			// any layer named in VK_LOADER_LAYERS_DISABLE, and RTSS's own manifest disables it on DISABLE_RTSS_LAYER.
			// A player who sets either himself keeps his choice)
			if (!getenv("PYROS_ALLOW_RTSS"))
			{
				if (!getenv("VK_LOADER_LAYERS_DISABLE")) _putenv_s("VK_LOADER_LAYERS_DISABLE", "*RTSS*");
				if (!getenv("DISABLE_RTSS_LAYER")) _putenv_s("DISABLE_RTSS_LAYER", "1");
			}
#endif
			if (volkInitialize() != VK_SUCCESS) { fprintf(stderr, "Vulkan: no loader\n"); return false; }
			std::vector<const char*> ext = { VK_KHR_SURFACE_EXTENSION_NAME };
			VkInstanceCreateFlags flags = 0;
#if defined(__APPLE__)
			ext.push_back("VK_EXT_metal_surface");
			ext.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
			flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#elif defined(_WIN32)
			ext.push_back("VK_KHR_win32_surface");
#else
			ext.push_back(s.kind == SurfaceSource::Wayland ? "VK_KHR_wayland_surface" : "VK_KHR_xlib_surface");
#endif
			// (HDR output asked for - PYROS_HDR: the colour spaces past sRGB's, where the loader has them)
			if (WantsHdrOutput())
			{
				uint32_t n = 0; vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
				std::vector<VkExtensionProperties> props(n); vkEnumerateInstanceExtensionProperties(nullptr, &n, props.data());
				for (const VkExtensionProperties &e : props) if (!strcmp(e.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)) { ext.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME); colorSpaces = true; }
				if (!colorSpaces) fprintf(stderr, "Vulkan: HDR asked for, but the loader has no %s - SDR\n", VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
			}
			VkApplicationInfo app = {}; app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO; app.pApplicationName = "Pyros3D"; app.apiVersion = VK_API_VERSION_1_3;
			VkInstanceCreateInfo ici = {}; ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; ici.flags = flags; ici.pApplicationInfo = &app;
			ici.enabledExtensionCount = (uint32_t)ext.size(); ici.ppEnabledExtensionNames = ext.data();
			const char* layers[] = { "VK_LAYER_KHRONOS_validation" };
			const char* v = getenv("PYROS_VK_VALIDATION");
			if (v && v[0] == '1')
			{
				// (only where the loader has it: asked for and missing, the instance is not made at all)
				uint32_t ln = 0; vkEnumerateInstanceLayerProperties(&ln, nullptr);
				std::vector<VkLayerProperties> lp(ln); vkEnumerateInstanceLayerProperties(&ln, lp.data());
				bool have = false; for (const VkLayerProperties &l : lp) if (strcmp(l.layerName, layers[0]) == 0) have = true;
				// (and its objects named, the renderer's names for them - the layer's messages say which texture, which pipeline)
				if (have) { ici.enabledLayerCount = 1; ici.ppEnabledLayerNames = layers; ext.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); ici.enabledExtensionCount = (uint32_t)ext.size(); ici.ppEnabledExtensionNames = ext.data(); naming = true; }
				else fprintf(stderr, "Vulkan: PYROS_VK_VALIDATION set, but the loader has no VK_LAYER_KHRONOS_validation (VK_LAYER_PATH) - without it\n");
			}
			if (vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS) { fprintf(stderr, "Vulkan: no instance\n"); return false; }
			volkLoadInstance(instance);

#if defined(__APPLE__)
			if (s.kind == SurfaceSource::MetalLayer)
			{
				VkMetalSurfaceCreateInfoEXT mi = {}; mi.sType = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT; mi.pLayer = (const CAMetalLayer*)s.a;
				// (through the instance: whatever platforms the loader's volk was built for)
				PFN_vkCreateMetalSurfaceEXT createMetal = (PFN_vkCreateMetalSurfaceEXT)vkGetInstanceProcAddr(instance, "vkCreateMetalSurfaceEXT");
				if (!createMetal || createMetal(instance, &mi, nullptr, &surface) != VK_SUCCESS) { fprintf(stderr, "Vulkan: no surface\n"); return false; }
			}
#elif defined(_WIN32)
			if (s.kind == SurfaceSource::Win32)
			{
				VkWin32SurfaceCreateInfoKHR wi = {}; wi.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR; wi.hwnd = (HWND)s.a; wi.hinstance = (HINSTANCE)s.b;
				PFN_vkCreateWin32SurfaceKHR createWin32 = (PFN_vkCreateWin32SurfaceKHR)vkGetInstanceProcAddr(instance, "vkCreateWin32SurfaceKHR");
				if (!createWin32 || createWin32(instance, &wi, nullptr, &surface) != VK_SUCCESS) { fprintf(stderr, "Vulkan: no surface\n"); return false; }
			}
#endif
			// the first device that draws to the surface, a discrete one first
			uint32_t n = 0; vkEnumeratePhysicalDevices(instance, &n, nullptr);
			std::vector<VkPhysicalDevice> devs(n); vkEnumeratePhysicalDevices(instance, &n, devs.data());
			int best = -1;
			for (uint32_t i = 0; i < n; i++)
			{
				uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qn, nullptr);
				std::vector<VkQueueFamilyProperties> qs(qn); vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qn, qs.data());
				for (uint32_t q = 0; q < qn; q++)
				{
					VkBool32 present = VK_FALSE; if (surface) vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], q, surface, &present);
					if ((qs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present)
					{
						VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(devs[i], &pp);
						const int score = pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
						if (score > best) { best = score; phys = devs[i]; family = q; }
						break;
					}
				}
			}
			if (!phys) { fprintf(stderr, "Vulkan: no device draws to this surface\n"); return false; }
			VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(phys, &pp);
			timestampPeriod = pp.limits.timestampPeriod;
			caps.name = std::string(pp.deviceName) + " (Vulkan " + std::to_string(VK_API_VERSION_MAJOR(pp.apiVersion)) + "." + std::to_string(VK_API_VERSION_MINOR(pp.apiVersion)) + ")";
			caps.timestamps = pp.limits.timestampComputeAndGraphics;
			drawsInOrder = pp.vendorID != 0x106B;
			caps.multiDrawIndirect = true; caps.indirectCount = VK_API_VERSION_MINOR(pp.apiVersion) >= 2;

			uint32_t en = 0; vkEnumerateDeviceExtensionProperties(phys, nullptr, &en, nullptr);
			std::vector<VkExtensionProperties> exts(en); vkEnumerateDeviceExtensionProperties(phys, nullptr, &en, exts.data());
			auto has = [&](const char* name) { for (auto &e : exts) if (!strcmp(e.extensionName, name)) return true; return false; };
			std::vector<const char*> dext = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
			if (has("VK_KHR_portability_subset")) dext.push_back("VK_KHR_portability_subset");

			// (what the device has, asked first: only that is asked for - MoltenVK has no indirect count)
			// (and ray queries, where the device has the three extensions and their features - PYROS_RAY_QUERY=0 to go without)
			const bool rtExts = has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) && has(VK_KHR_RAY_QUERY_EXTENSION_NAME) && has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME)
				&& !(getenv("PYROS_RAY_QUERY") && getenv("PYROS_RAY_QUERY")[0] == '0');
			VkPhysicalDeviceAccelerationStructureFeaturesKHR hAs = {}; hAs.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
			VkPhysicalDeviceRayQueryFeaturesKHR hRq = {}; hRq.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR; hRq.pNext = &hAs;
			VkPhysicalDeviceVulkan13Features h13 = {}; h13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES; h13.pNext = rtExts ? (void*)&hRq : nullptr;
			VkPhysicalDeviceVulkan12Features h12 = {}; h12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES; h12.pNext = &h13;
			VkPhysicalDeviceFeatures2 have = {}; have.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2; have.pNext = &h12;
			vkGetPhysicalDeviceFeatures2(phys, &have);
			if (!h13.dynamicRendering || !h13.synchronization2) { fprintf(stderr, "Vulkan: %s has no dynamic rendering / synchronization2\n", pp.deviceName); return false; }
			caps.indirectCount = h12.drawIndirectCount == VK_TRUE;
			VkPhysicalDeviceVulkan13Features f13 = {}; f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES; f13.dynamicRendering = VK_TRUE; f13.synchronization2 = VK_TRUE;
			VkPhysicalDeviceVulkan12Features f12 = {}; f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES; f12.pNext = &f13; f12.drawIndirectCount = h12.drawIndirectCount;
			VkPhysicalDeviceAccelerationStructureFeaturesKHR fAs = {}; fAs.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
			VkPhysicalDeviceRayQueryFeaturesKHR fRq = {}; fRq.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR; fRq.pNext = &fAs;
			caps.rayQuery = rtExts && hAs.accelerationStructure && hRq.rayQuery && h12.bufferDeviceAddress;
			if (caps.rayQuery)
			{
				fAs.accelerationStructure = VK_TRUE; fRq.rayQuery = VK_TRUE; f12.bufferDeviceAddress = VK_TRUE; f13.pNext = &fRq;
				dext.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME); dext.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME); dext.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
			}
			VkPhysicalDeviceFeatures2 f2 = {}; f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2; f2.pNext = &f12;
			f2.features.samplerAnisotropy = have.features.samplerAnisotropy; f2.features.multiDrawIndirect = have.features.multiDrawIndirect;
			f2.features.occlusionQueryPrecise = have.features.occlusionQueryPrecise; preciseQueries = have.features.occlusionQueryPrecise;
			f2.features.textureCompressionBC = have.features.textureCompressionBC; caps.bc = have.features.textureCompressionBC;
			// (a read past a buffer's end gives zeros, not a page fault: MoltenVK forgives one, NVIDIA loses the device over it -
			// PYROS_VK_ROBUST=0 to go without)
			f2.features.robustBufferAccess = have.features.robustBufferAccess && !(getenv("PYROS_VK_ROBUST") && getenv("PYROS_VK_ROBUST")[0] == '0');
			if (has(VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME)) { dext.push_back(VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME); nvCheckpoints = true; }
			const float prio = 1.f;
			VkDeviceQueueCreateInfo qci = {}; qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO; qci.queueFamilyIndex = family; qci.queueCount = 1; qci.pQueuePriorities = &prio;
			VkDeviceCreateInfo dci = {}; dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO; dci.pNext = &f2;
			dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci; dci.enabledExtensionCount = (uint32_t)dext.size(); dci.ppEnabledExtensionNames = dext.data();
			const VkResult dr = vkCreateDevice(phys, &dci, nullptr, &device);
			if (dr != VK_SUCCESS) { fprintf(stderr, "Vulkan: no device (%d)\n", (int)dr); return false; }
			volkLoadDevice(device);
			if (!vkCmdSetCheckpointNV || !vkGetQueueCheckpointDataNV) nvCheckpoints = false;
			vkGetDeviceQueue(device, family, 0, &queue);

			VmaVulkanFunctions vf = {}; vf.vkGetInstanceProcAddr = vkGetInstanceProcAddr; vf.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
			VmaAllocatorCreateInfo ai = {}; ai.physicalDevice = phys; ai.device = device; ai.instance = instance; ai.vulkanApiVersion = VK_API_VERSION_1_3; ai.pVulkanFunctions = &vf;
			if (caps.rayQuery) ai.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
			vf.vkAllocateMemory = TimedAllocateMemory;     // (GPU.MemTakenMb / Ms: a block taken mid-game is a frame's pause)
			vmaCreateAllocator(&ai, &vma);
			if (caps.rayQuery)
			{
				// (the scene's set, a frame each; the builds' command buffers; the scratch's alignment)
				VkPhysicalDeviceAccelerationStructurePropertiesKHR asp = {}; asp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
				VkPhysicalDeviceProperties2 p2 = {}; p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2; p2.pNext = &asp;
				vkGetPhysicalDeviceProperties2(phys, &p2);
				if (asp.minAccelerationStructureScratchOffsetAlignment) rtScratchAlign = asp.minAccelerationStructureScratchOffsetAlignment;
				VkDescriptorSetLayoutBinding rb = {}; rb.binding = 0; rb.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR; rb.descriptorCount = 1;
				rb.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
				VkDescriptorSetLayoutCreateInfo rl = {}; rl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO; rl.bindingCount = 1; rl.pBindings = &rb;
				VkDescriptorPoolSize rs = { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, kFrames };
				VkDescriptorPoolCreateInfo rp = {}; rp.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO; rp.maxSets = kFrames; rp.poolSizeCount = 1; rp.pPoolSizes = &rs;
				VkCommandPoolCreateInfo cp = {}; cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; cp.queueFamilyIndex = family;
				bool ok = vkCreateDescriptorSetLayout(device, &rl, nullptr, &rtLayout) == VK_SUCCESS && vkCreateDescriptorPool(device, &rp, nullptr, &rtPool) == VK_SUCCESS
					&& vkCreateCommandPool(device, &cp, nullptr, &rtCmdPool) == VK_SUCCESS && vkCreateAccelerationStructureKHR && vkCmdBuildAccelerationStructuresKHR;
				for (uint32_t i = 0; ok && i < kFrames; i++)
				{
					VkDescriptorSetAllocateInfo da = {}; da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO; da.descriptorPool = rtPool; da.descriptorSetCount = 1; da.pSetLayouts = &rtLayout;
					VkCommandBufferAllocateInfo ca = {}; ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; ca.commandPool = rtCmdPool; ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount = 1;
					ok = vkAllocateDescriptorSets(device, &da, &rtSets[i]) == VK_SUCCESS && vkAllocateCommandBuffers(device, &ca, &rtCmds[i]) == VK_SUCCESS;
				}
				if (!ok) { fprintf(stderr, "Vulkan: ray queries could not be set up - traced by the shaders' own BVH\n"); caps.rayQuery = false; }
			}

			width = s.width; height = s.height; vsync = s.vsync;
			if (!CreateSwapchain()) return false;

			// (the pipelines built in earlier runs, from the temporary folder: the driver checks the data is its own and this
			// device's, and starts empty where it is not - the shaders were compiled again on every start)
			{
				const char* tmp = getenv("TEMP"); if (!tmp) tmp = getenv("TMPDIR"); if (!tmp) tmp = "/tmp";
				char id[64]; snprintf(id, sizeof(id), "%04x-%04x-%u", pp.vendorID, pp.deviceID, pp.driverVersion);
				cachePath = std::string(tmp) + "/pyros3d-pipelines-" + id + ".bin";
			}
			std::vector<uint8_t> cached;
			if (FILE* cf = fopen(cachePath.c_str(), "rb")) { fseek(cf, 0, SEEK_END); const long n = ftell(cf); fseek(cf, 0, SEEK_SET); if (n > 0) { cached.resize((size_t)n); if (fread(cached.data(), 1, (size_t)n, cf) != (size_t)n) cached.clear(); } fclose(cf); }
			VkPipelineCacheCreateInfo pci = {}; pci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
			pci.initialDataSize = cached.size(); pci.pInitialData = cached.empty() ? nullptr : cached.data();
			if (vkCreatePipelineCache(device, &pci, nullptr, &pipelineCache) != VK_SUCCESS) { pci.initialDataSize = 0; pci.pInitialData = nullptr; vkCreatePipelineCache(device, &pci, nullptr, &pipelineCache); }

			// group 0: a draw's data at a dynamic offset into the ring
			VkDescriptorSetLayoutBinding b = {}; b.binding = 0; b.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; b.descriptorCount = 1;
			b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
			VkDescriptorSetLayoutCreateInfo lci = {}; lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO; lci.bindingCount = 1; lci.pBindings = &b;
			vkCreateDescriptorSetLayout(device, &lci, nullptr, &drawLayout);
			VkDescriptorPoolSize sizes[] = { { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 16 + 16384 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 4096 }, { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 65536 }, { VK_DESCRIPTOR_TYPE_SAMPLER, 16384 },
				{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16384 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16384 } };
			VkDescriptorPoolCreateInfo dp = {}; dp.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO; dp.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
			dp.maxSets = 32768; dp.poolSizeCount = (uint32_t)(sizeof(sizes) / sizeof(sizes[0])); dp.pPoolSizes = sizes;     // (all of them: a 5 here left the storage buffers - the bones - out)
			vkCreateDescriptorPool(device, &dp, nullptr, &descPool);
			BufferDesc rd; rd.size = kDrawDataBytes * kFrames; rd.usage = BufUniform; rd.memory = Memory::Upload;
			drawRing = CreateBuffer(rd, nullptr).id;
			VkDescriptorSetAllocateInfo da = {}; da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO; da.descriptorPool = descPool; da.descriptorSetCount = 1; da.pSetLayouts = &drawLayout;
			vkAllocateDescriptorSets(device, &da, &drawSet);
			VkDescriptorBufferInfo bi = { buffers.Get(drawRing)->buffer, 0, kDrawDataSlot };
			VkWriteDescriptorSet w = {}; w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w.dstSet = drawSet; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w.pBufferInfo = &bi;
			vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);

			for (uint32_t i = 0; i < kFrames; i++)
			{
				VkFenceCreateInfo fi = {}; fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO; fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
				vkCreateFence(device, &fi, nullptr, &frames[i].fence);
				VkSemaphoreCreateInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
				vkCreateSemaphore(device, &si, nullptr, &frames[i].acquired);
				if (caps.timestamps)
				{
					VkQueryPoolCreateInfo qp = {}; qp.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO; qp.queryType = VK_QUERY_TYPE_TIMESTAMP; qp.queryCount = kTimedPasses * 2;
					vkCreateQueryPool(device, &qp, nullptr, &frames[i].queries);
				}
			}
			const uint32_t threads = std::max(2u, std::thread::hardware_concurrency() / 2);
			for (uint32_t i = 0; i < threads; i++)
				workers.emplace_back([this]() {
					for (;;)
					{
						std::function<void()> job;
						{ std::unique_lock<std::mutex> l(jobMutex); jobCv.wait(l, [this]() { return stopping || !jobs.empty(); }); if (stopping && jobs.empty()) return; job = std::move(jobs.front()); jobs.pop_front(); }
						job();
					}
				});
			return true;
		}

		bool VulkanDevice::CreateSwapchain()
		{
			VkSurfaceCapabilitiesKHR sc; vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &sc);
			uint32_t fn = 0; vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fn, nullptr);
			std::vector<VkSurfaceFormatKHR> fs(fn); vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fn, fs.data());
			VkSurfaceFormatKHR chosen = fs.empty() ? VkSurfaceFormatKHR{ VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR } : fs[0];
			// (sRGB pixels in the sRGB colour space: the same format is offered in others - MoltenVK lists it
			// with linear and wide-gamut ones too - and in a linear one the system encodes the picture again)
			for (auto &f : fs) if (f.format == VK_FORMAT_B8G8R8A8_SRGB && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { chosen = f; break; }
			// (HDR: half floats in extended linear sRGB - 1 SDR white, more brighter - as Metal's EDR layer; shaders
			// write linear values, nothing to encode)
			hdrOutput = false;
			if (colorSpaces)
				for (auto &f : fs) if (f.format == VK_FORMAT_R16G16B16A16_SFLOAT && f.colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) { chosen = f; hdrOutput = true; break; }
			if (colorSpaces && !hdrOutput) fprintf(stderr, "Vulkan: HDR asked for, but the surface has no extended linear sRGB - SDR\n");
			else if (hdrOutput) fprintf(stderr, "Vulkan: HDR output (extended linear sRGB), headroom now %.2f\n", DisplayHeadroom());
			if (getenv("PYROS_SHOW_FORMATS")) for (auto &f : fs) fprintf(stderr, "Vulkan surface format %d colour space %d\n", (int)f.format, (int)f.colorSpace);
			swapFormat = chosen.format;
			uint32_t pn = 0; vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pn, nullptr);
			std::vector<VkPresentModeKHR> pms(pn); vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &pn, pms.data());
			presentMode = VK_PRESENT_MODE_FIFO_KHR;
			// (no vsync: mailbox where there is one - as fast, and only whole frames shown; immediate tore every frame
			// across the screen, and turning, the picture came apart in slices of several frames: trails. PYROS_PRESENT=
			// immediate: that, for who wants the last millisecond)
			if (!vsync)
			{
				const char* want = getenv("PYROS_PRESENT");
				const bool tear = want && strcmp(want, "immediate") == 0;
				bool mailbox = false, immediate = false;
				for (auto m : pms) { mailbox |= m == VK_PRESENT_MODE_MAILBOX_KHR; immediate |= m == VK_PRESENT_MODE_IMMEDIATE_KHR; }
				if (mailbox && !tear) presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
				else if (immediate) presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
				else if (mailbox) presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
			}
			VkExtent2D ext = sc.currentExtent.width != 0xFFFFFFFFu ? sc.currentExtent : VkExtent2D{ width, height };
			width = ext.width; height = ext.height;
			VkSwapchainCreateInfoKHR ci = {}; ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR; ci.surface = surface;
			// (PYROS_SWAP_IMAGES=n: more of them, to see whether the GPU waits for one)
			static const char* wantImages = getenv("PYROS_SWAP_IMAGES");
			const uint32_t images = wantImages ? (uint32_t)std::max(2, atoi(wantImages)) : 3u;
			ci.minImageCount = std::min(std::max(images, sc.minImageCount), sc.maxImageCount ? sc.maxImageCount : 8u);
			ci.imageFormat = chosen.format; ci.imageColorSpace = chosen.colorSpace; ci.imageExtent = ext; ci.imageArrayLayers = 1;
			ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;     // (copied from: a test's capture)
			ci.preTransform = sc.currentTransform; ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; ci.presentMode = presentMode; ci.clipped = VK_TRUE;
			// (the old images let go of first, and not handed on as oldSwapchain: overlay layers - RivaTuner's - crashed in
			// the driver presenting after a swapchain made from a retired one; the GPU idle before any of it)
			if (swapchain) { vkDeviceWaitIdle(device); for (uint32_t t : swapTextures) Destroy(Texture{ t }); for (VkSemaphore s : renderDone) vkDestroySemaphore(device, s, nullptr); vkDestroySwapchainKHR(device, swapchain, nullptr); swapchain = VK_NULL_HANDLE; swapTextures.clear(); renderDone.clear(); }
			ci.oldSwapchain = VK_NULL_HANDLE;
			VkSwapchainKHR fresh = VK_NULL_HANDLE;
			if (vkCreateSwapchainKHR(device, &ci, nullptr, &fresh) != VK_SUCCESS) { fprintf(stderr, "Vulkan: no swapchain\n"); return false; }
			swapchain = fresh; swapTextures.clear(); renderDone.clear();
			uint32_t in = 0; vkGetSwapchainImagesKHR(device, swapchain, &in, nullptr);
			std::vector<VkImage> imgs(in); vkGetSwapchainImagesKHR(device, swapchain, &in, imgs.data());
			for (VkImage img : imgs)
			{
				TextureRec r; r.image = img; r.swapchain = true; r.desc.width = width; r.desc.height = height;
				r.desc.format = BackbufferFormat(); r.desc.usage = TexColorTarget;
				VkImageViewCreateInfo vi = {}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO; vi.image = img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = swapFormat;
				vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
				vkCreateImageView(device, &vi, nullptr, &r.view);
				swapTextures.push_back(textures.Add(r));
				VkSemaphoreCreateInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO; VkSemaphore sem; vkCreateSemaphore(device, &si, nullptr, &sem); renderDone.push_back(sem);
			}
			std::string pm = presentMode == VK_PRESENT_MODE_IMMEDIATE_KHR ? ", present immediate" : presentMode == VK_PRESENT_MODE_MAILBOX_KHR ? ", present mailbox" : ", present fifo (vsync)";
			// (the device's name says how it presents now: SetVSync changes it)
			{ const size_t at = caps.name.find(", present"); if (at != std::string::npos) caps.name.erase(at); caps.name += pm; }
			return true;
		}

		VulkanDevice::~VulkanDevice()
		{
			if (cacheSaver.joinable()) cacheSaver.join();
			if (device) vkDeviceWaitIdle(device);
			if (overdraw) vkDestroyQueryPool(device, overdraw, nullptr);
			if (device) ReapShots(true);
			for (Frame &f : frames) { for (std::function<void()> &r : f.retire) r(); f.retire.clear(); }     // (all done now)
			if (caps.rayQuery && device)
			{
				for (uint32_t i = 0; i < kFrames; i++) { if (rtScenes[i]) vkDestroyAccelerationStructureKHR(device, rtScenes[i], nullptr); RtFree(rtSceneStorage[i]); RtFree(rtInstances[i]); RtFree(rtScratch[i]); }
				for (size_t i = 0; i < rayGeometries.items.size(); i++) if (rayGeometries.alive[i]) { RayGeometryRec &g = rayGeometries.items[i]; if (g.as) vkDestroyAccelerationStructureKHR(device, g.as, nullptr); RtFree(g.storage); }
				if (rtCmdPool) vkDestroyCommandPool(device, rtCmdPool, nullptr);
				if (rtPool) vkDestroyDescriptorPool(device, rtPool, nullptr);
				if (rtLayout) vkDestroyDescriptorSetLayout(device, rtLayout, nullptr);
			}
			{ std::lock_guard<std::mutex> l(jobMutex); stopping = true; } jobCv.notify_all();
			for (std::thread &t : workers) t.join();
			// (the rest goes with the process: a test program; the engine's will free what it made)
		}

		Buffer VulkanDevice::CreateBuffer(const BufferDesc &d, const void* initial)
		{
			VkBufferCreateInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bi.size = std::max<uint64_t>(4, d.size);
			if (d.usage & BufVertex) bi.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
			if (d.usage & BufIndex) bi.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
			if (d.usage & BufUniform) bi.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
			if (d.usage & BufStorage) bi.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
			if (d.usage & BufIndirect) bi.usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
			bi.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
			VmaAllocationCreateInfo ac = {}; ac.usage = VMA_MEMORY_USAGE_AUTO;
			if (d.memory == Memory::Upload) ac.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
			if (d.memory == Memory::Readback) ac.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
			BufferRec r; r.size = bi.size;
			VmaAllocationInfo info = {};
			if (vmaCreateBuffer(vma, &bi, &ac, &r.buffer, &r.alloc, &info) != VK_SUCCESS) return Buffer();
			r.mapped = info.pMappedData;
			Buffer h; h.id = buffers.Add(r);
			// (its first bytes copied at once, in a submit of their own - not with the frame's uploads: a mesh made mid-frame may be
			// read before the frame is submitted - its ray-tracing structure is built from it there and then)
			if (initial) { uploadAtOnce = true; Upload(h, 0, initial, d.size); uploadAtOnce = false; }
			return h;
		}
		void VulkanDevice::Destroy(Buffer b)
		{
			if (BufferRec* r = buffers.Get(b.id))
			{
				const VkBuffer buffer = r->buffer; const VmaAllocation alloc = r->alloc;
				frames[frame].retire.push_back([this, buffer, alloc] { vmaDestroyBuffer(vma, buffer, alloc); });
				buffers.Remove(b.id);
			}
		}
		void VulkanDevice::Destroy(Texture t)
		{
			if (TextureRec* r = textures.Get(t.id))
			{
				const VkImageView view = r->view; const VkImage image = r->swapchain ? VK_NULL_HANDLE : r->image; const VmaAllocation alloc = r->alloc;
				// (a swapchain's own images are the swapchain's, and it is remade only once the device is idle)
				if (r->swapchain) { if (view) vkDestroyImageView(device, view, nullptr); }
				else frames[frame].retire.push_back([this, view, image, alloc] { if (view) vkDestroyImageView(device, view, nullptr); if (image) vmaDestroyImage(vma, image, alloc); });
				textures.Remove(t.id);
			}
		}

		void VulkanDevice::OneShot(const std::function<void(VkCommandBuffer)> &f)
		{
			// (loading: a command buffer of its own, waited for - never in a frame)
			VkCommandPool pool; VkCommandPoolCreateInfo cp = {}; cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cp.queueFamilyIndex = family; cp.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
			vkCreateCommandPool(device, &cp, nullptr, &pool);
			VkCommandBufferAllocateInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; ai.commandPool = pool; ai.commandBufferCount = 1; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			VkCommandBuffer cmd; vkAllocateCommandBuffers(device, &ai, &cmd);
			VkCommandBufferBeginInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			vkBeginCommandBuffer(cmd, &bi); f(cmd); vkEndCommandBuffer(cmd);
			VkFence fence; VkFenceCreateInfo fi = {}; fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO; vkCreateFence(device, &fi, nullptr, &fence);
			VkSubmitInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
			{ std::lock_guard<std::mutex> l(recordMutex); vkQueueSubmit(queue, 1, &si, fence); }
			vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
			vkDestroyFence(device, fence, nullptr); vkDestroyCommandPool(device, pool, nullptr);
		}

		void VulkanDevice::OneShotLater(const std::function<void(VkCommandBuffer)> &f, const std::function<void()> &done)
		{
			LaterShot l; l.done = done;
			VkCommandPoolCreateInfo cp = {}; cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cp.queueFamilyIndex = family; cp.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
			vkCreateCommandPool(device, &cp, nullptr, &l.pool);
			VkCommandBufferAllocateInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; ai.commandPool = l.pool; ai.commandBufferCount = 1; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			VkCommandBuffer cmd; vkAllocateCommandBuffers(device, &ai, &cmd);
			VkCommandBufferBeginInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			vkBeginCommandBuffer(cmd, &bi); f(cmd); vkEndCommandBuffer(cmd);
			VkFenceCreateInfo fi = {}; fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO; vkCreateFence(device, &fi, nullptr, &l.fence);
			VkSubmitInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
			{ std::lock_guard<std::mutex> lk(recordMutex); vkQueueSubmit(queue, 1, &si, l.fence); }
			std::lock_guard<std::mutex> lk(laterShotsMutex);
			laterShots.push_back(l);
		}

		void VulkanDevice::ReapShots(const bool wait)
		{
			std::vector<LaterShot> finished;
			{
				std::lock_guard<std::mutex> lk(laterShotsMutex);
				for (size_t i = 0; i < laterShots.size();)
					if (wait ? vkWaitForFences(device, 1, &laterShots[i].fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS : vkGetFenceStatus(device, laterShots[i].fence) == VK_SUCCESS)
					{ finished.push_back(laterShots[i]); laterShots.erase(laterShots.begin() + i); }
					else i++;
			}
			for (LaterShot &l : finished)
			{
				vkDestroyFence(device, l.fence, nullptr); vkDestroyCommandPool(device, l.pool, nullptr);
				if (l.done) l.done();
			}
		}

		void VulkanDevice::Upload(Buffer to, uint64_t offset, const void* data, uint64_t size)
		{
			BufferRec* r = buffers.Get(to.id);
			if (!r) return;
			if (r->mapped) { memcpy((uint8_t*)r->mapped + offset, data, size); return; }
			stagedUploads++;     // (a staged copy of its own: a submit, a pool, a fence - GPU.uploads)
			BufferDesc sd; sd.size = size; sd.memory = Memory::Upload;
			Buffer staging = CreateBuffer(sd, nullptr);
			memcpy(buffers.Get(staging.id)->mapped, data, size);
			VkBuffer src = buffers.Get(staging.id)->buffer, dst = r->buffer;
			// In a frame: its copy in the frame's one upload list, submitted ahead of its others - not a submit, a pool and a
			// fence of its own (a HUD's text, rewritten: 17 a frame, each with the GPU waiting for all before it)
			// (whether it takes them asked with the lock held: from another thread, just as the frame was submitted, it went into a
			// list nobody submits, written again after its memory was reset - NVIDIA's driver stopped the program)
			std::unique_lock<std::mutex> lk(recordMutex);
			if (uploadsOpen && !uploadAtOnce)
			{
				Frame &f = frames[frame];
				if (!f.uploads)
				{
					f.uploads = FrameCommandBuffer();
					VkMemoryBarrier2 mb = {}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
					mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
					mb.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; mb.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
					VkDependencyInfo d = {}; d.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO; d.memoryBarrierCount = 1; d.pMemoryBarriers = &mb;
					vkCmdPipelineBarrier2(f.uploads, &d);
				}
				VkBufferCopy c = { 0, offset, size }; vkCmdCopyBuffer(f.uploads, src, dst, 1, &c);
				const VkBuffer sb = buffers.Get(staging.id)->buffer; const VmaAllocation sa = buffers.Get(staging.id)->alloc;
				f.retire.push_back([this, sb, sa] { vmaDestroyBuffer(vma, sb, sa); });     // (freed once the frame is done)
				buffers.Remove(staging.id);
				return;
			}
			lk.unlock();
			// (not waited for: a mesh's buffers made mid-frame stood the frame still while the GPU caught up)
			// (fenced on both sides: after whatever was submitted before - a frame still drawing from the buffer - and before
			// whatever comes after reads it. Without, a draw on NVIDIA read a mesh half written, or the next one's bytes;
			// MoltenVK serialises enough that it never showed on a Mac - synchronization validation said it)
			OneShotLater([src, dst, offset, size](VkCommandBuffer cmd) {
				VkMemoryBarrier2 mb = {}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
				mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
				mb.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; mb.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
				VkDependencyInfo d = {}; d.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO; d.memoryBarrierCount = 1; d.pMemoryBarriers = &mb;
				vkCmdPipelineBarrier2(cmd, &d);
				VkBufferCopy c = { 0, offset, size }; vkCmdCopyBuffer(cmd, src, dst, 1, &c);
				mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
				mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
				vkCmdPipelineBarrier2(cmd, &d);
			}, [this, staging] { Destroy(staging); });
		}

		Texture VulkanDevice::CreateTexture(const TextureDesc &d, const TextureData* data, uint32_t count)
		{
			VkImageCreateInfo ii = {}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
			ii.imageType = d.kind == TextureKind::Tex3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
			ii.format = ToVk(d.format); ii.extent = { d.width, d.height, d.kind == TextureKind::Tex3D ? d.depthOrLayers : 1u };
			ii.mipLevels = d.mips; ii.arrayLayers = d.kind == TextureKind::Cube ? 6u : (d.kind == TextureKind::Tex3D ? 1u : d.depthOrLayers);
			ii.samples = (VkSampleCountFlagBits)d.samples; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
			if (d.kind == TextureKind::Cube) ii.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
			if (d.usage & TexSampled) ii.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
			if (d.usage & TexStorage) ii.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
			if (d.usage & TexColorTarget) ii.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
			if (d.usage & TexDepthTarget) ii.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
			ii.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
			VmaAllocationCreateInfo ac = {}; ac.usage = VMA_MEMORY_USAGE_AUTO;
			TextureRec r; r.desc = d;
			if (vmaCreateImage(vma, &ii, &ac, &r.image, &r.alloc, nullptr) != VK_SUCCESS) return Texture();
			VkImageViewCreateInfo vi = {}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO; vi.image = r.image; vi.format = ii.format;
			vi.viewType = d.kind == TextureKind::Cube ? VK_IMAGE_VIEW_TYPE_CUBE : d.kind == TextureKind::Tex2DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : d.kind == TextureKind::Tex3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
			vi.subresourceRange = { (VkImageAspectFlags)(IsDepth(d.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, d.mips, 0, ii.arrayLayers };
			vkCreateImageView(device, &vi, nullptr, &r.view);
			Name(VK_OBJECT_TYPE_IMAGE, (uint64_t)r.image, d.debugName); Name(VK_OBJECT_TYPE_IMAGE_VIEW, (uint64_t)r.view, d.debugName);
			Texture h; h.id = textures.Add(r);
			if (data && count) Upload(h, data, count);
			else if ((d.usage & TexSampled) && d.samples <= 1)
			{
				// (one sampled before anything is drawn into it - last frame's clouds on the first, a depth read before its
				// pass first ran: in the layout a read wants, its contents whatever they are)
				// (not waited for: a texture made mid-frame - an impostor bake's, a scene's - waited for the whole GPU, 35 ms)
				TextureRec* made = textures.Get(h.id);
				const VkImageLayout read = IsDepth(d.format) ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
				OneShotLater([&](VkCommandBuffer cmd) { Transition(cmd, *made, read); }, nullptr);
			}
			return h;
		}

		void VulkanDevice::Upload(Texture to, const TextureData* data, uint32_t count)
		{
			TextureRec* r = textures.Get(to.id);
			if (!r) return;
			uint64_t total = 0; for (uint32_t i = 0; i < count; i++) total += (data[i].size + 15) & ~15ull;
			BufferDesc sd; sd.size = total; sd.memory = Memory::Upload;
			Buffer staging = CreateBuffer(sd, nullptr);
			BufferRec* s = buffers.Get(staging.id);
			std::vector<VkBufferImageCopy> copies;
			uint64_t at = 0;
			for (uint32_t i = 0; i < count; i++)
			{
				memcpy((uint8_t*)s->mapped + at, data[i].bytes, data[i].size);
				VkBufferImageCopy c = {}; c.bufferOffset = at;
				// (a 3D texture's `layer` is its depth slice: at a z, in its one layer)
				const bool volume = r->desc.kind == TextureKind::Tex3D;
				c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, data[i].mip, volume ? 0u : data[i].layer, 1 };
				c.imageOffset = { 0, 0, volume ? (int32_t)data[i].layer : 0 };
				c.imageExtent = { std::max(1u, r->desc.width >> data[i].mip), std::max(1u, r->desc.height >> data[i].mip), 1 };
				copies.push_back(c); at += (data[i].size + 15) & ~15ull;
			}
			VkBuffer src = s->buffer;
			// (not waited for: the staging buffer freed once the copy is seen done - an FFT sea's maps, written every frame,
			// waited for the GPU every frame)
			OneShotLater([&](VkCommandBuffer cmd) {
				Transition(cmd, *r, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
				vkCmdCopyBufferToImage(cmd, src, r->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)copies.size(), copies.data());
				Transition(cmd, *r, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
			}, [this, staging] { Destroy(staging); });
		}

		Sampler VulkanDevice::CreateSampler(const SamplerDesc &d)
		{
			VkSamplerCreateInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
			si.magFilter = d.mag == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; si.minFilter = d.min == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
			si.mipmapMode = d.mip == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
			si.addressModeU = ToVk(d.u); si.addressModeV = ToVk(d.v); si.addressModeW = ToVk(d.w);
			si.mipLodBias = d.lodBias; si.anisotropyEnable = d.anisotropy > 1.f; si.maxAnisotropy = std::min(16.f, d.anisotropy);
			si.compareEnable = d.compare; si.compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; si.maxLod = VK_LOD_CLAMP_NONE;
			VkSampler s; vkCreateSampler(device, &si, nullptr, &s);
			Sampler h; h.id = samplers.Add(s); return h;
		}

		Shader VulkanDevice::CreateShader(const ShaderDesc &d)
		{
			if (!d.spirv) { fprintf(stderr, "Vulkan: shader '%s' has no SPIR-V\n", d.debugName ? d.debugName : "?"); return Shader(); }
			VkShaderModuleCreateInfo mi = {}; mi.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO; mi.codeSize = d.spirvWords * 4; mi.pCode = d.spirv;
			VkShaderModule m; if (vkCreateShaderModule(device, &mi, nullptr, &m) != VK_SUCCESS) return Shader();
			Shader h; h.id = shaders.Add(m);
			{ std::lock_guard<std::mutex> l(shaderNamesMutex); shaderNames[m] = d.debugName ? d.debugName : "?"; }     // (for what a failed pipeline says)
			return h;
		}

		VkDescriptorSetLayout VulkanDevice::MaterialLayout(const std::vector<BindingDesc> &m)
		{
			// (a RayScene entry is no binding of group 1: the frame's scene is set 2, the device's)
			std::vector<BindingDesc> mm;
			for (const BindingDesc &b : m) if (b.kind != BindingKind::RayScene) mm.push_back(b);
			std::vector<VkDescriptorSetLayoutBinding> bs(mm.size());
			for (size_t i = 0; i < mm.size(); i++)
			{
				const std::vector<BindingDesc> &m = mm;
				bs[i] = VkDescriptorSetLayoutBinding(); bs[i].binding = m[i].binding; bs[i].descriptorCount = 1;
				bs[i].stageFlags = (m[i].vertex ? VK_SHADER_STAGE_VERTEX_BIT : 0) | (m[i].fragment ? VK_SHADER_STAGE_FRAGMENT_BIT : 0) | (m[i].compute ? VK_SHADER_STAGE_COMPUTE_BIT : 0);
				switch (m[i].kind)
				{
				case BindingKind::Sampler: case BindingKind::ComparisonSampler: bs[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; break;
				case BindingKind::Uniform: bs[i].descriptorType = m[i].dynamic ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; break;
				case BindingKind::StorageRead: case BindingKind::StorageReadWrite: bs[i].descriptorType = m[i].dynamic ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; break;
				default: bs[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; break;
				}
			}
			VkDescriptorSetLayoutCreateInfo ci = {}; ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO; ci.bindingCount = (uint32_t)bs.size(); ci.pBindings = bs.data();
			VkDescriptorSetLayout l; vkCreateDescriptorSetLayout(device, &ci, nullptr, &l); return l;
		}

		Pipeline VulkanDevice::CreatePipeline(const GraphicsPipelineDesc &d)
		{
			VkShaderModule* vs = shaders.Get(d.vertex.id); VkShaderModule* fs = shaders.Get(d.fragment.id);
			if (!vs || !*vs) return Pipeline();
			PipelineRec* r = new PipelineRec(); r->name = d.debugName ? d.debugName : "";
			r->material = MaterialLayout(d.material); r->bindings = d.material;
			for (const BindingDesc &b : d.material) if (b.kind == BindingKind::RayScene) r->rayScene = caps.rayQuery;
			VkDescriptorSetLayout sets[3] = { drawLayout, r->material, rtLayout };
			VkPipelineLayoutCreateInfo pl = {}; pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO; pl.setLayoutCount = r->rayScene ? 3 : 2; pl.pSetLayouts = sets;
			vkCreatePipelineLayout(device, &pl, nullptr, &r->layout);
			cPending.fetch_add(1);
			// (copied: the compile is on a worker, after this returns)
			struct Desc { GraphicsPipelineDesc d; VkShaderModule vs, fs; VkFormat swap; };
			Desc* job = new Desc{ d, *vs, fs ? *fs : VK_NULL_HANDLE, swapFormat };
			Job([this, r, job]() {
				const GraphicsPipelineDesc &d = job->d;
				VkPipelineShaderStageCreateInfo st[2] = {};
				st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
				st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = job->vs; st[0].pName = "main";
				st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = job->fs; st[1].pName = "main";
				std::vector<VkVertexInputBindingDescription> vb; std::vector<VkVertexInputAttributeDescription> va;
				for (const VertexBinding &b : d.bindings) vb.push_back({ b.binding, b.stride, b.perInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX });
				for (const VertexAttribute &a : d.attributes) va.push_back({ a.location, a.binding, VertexFormat(a.format), a.offset });
				VkPipelineVertexInputStateCreateInfo vi = {}; vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
				vi.vertexBindingDescriptionCount = (uint32_t)vb.size(); vi.pVertexBindingDescriptions = vb.data();
				vi.vertexAttributeDescriptionCount = (uint32_t)va.size(); vi.pVertexAttributeDescriptions = va.data();
				VkPipelineInputAssemblyStateCreateInfo ia = {}; ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
				ia.topology = d.topology == Topology::Lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : d.topology == Topology::Points ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
					: d.topology == Topology::TriangleStrip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
				VkPipelineViewportStateCreateInfo vp = {}; vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO; vp.viewportCount = 1; vp.scissorCount = 1;
				VkPipelineRasterizationStateCreateInfo rs = {}; rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
				rs.polygonMode = VK_POLYGON_MODE_FILL; rs.lineWidth = 1.f;
				rs.cullMode = d.cull == Cull::Back ? VK_CULL_MODE_BACK_BIT : d.cull == Cull::Front ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
				// (the viewport turned over - clip space y up - makes Vulkan take winding as WebGPU and GL do:
				// counter-clockwise is counter-clockwise, nothing to swap)
				rs.frontFace = d.frontCounterClockwise ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
				rs.depthBiasEnable = d.depthBiasConstant != 0.f || d.depthBiasSlope != 0.f; rs.depthBiasConstantFactor = d.depthBiasConstant; rs.depthBiasSlopeFactor = d.depthBiasSlope;
				VkPipelineMultisampleStateCreateInfo ms = {}; ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
				ms.rasterizationSamples = (VkSampleCountFlagBits)std::max<uint8_t>(1, d.samples); ms.alphaToCoverageEnable = d.alphaToCoverage;
				VkPipelineDepthStencilStateCreateInfo ds = {}; ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
				ds.depthTestEnable = d.depthFormat != Format::Unknown && d.depthTest; ds.depthWriteEnable = d.depthFormat != Format::Unknown && d.depthWrite; ds.depthCompareOp = ToVk(d.depthCompare);
				VkPipelineColorBlendAttachmentState cb[8] = {};
				VkFormat colorFormats[8] = {};
				for (uint32_t i = 0; i < d.colorCount; i++)
				{
					colorFormats[i] = d.colorFormats[i] == Format::Unknown ? job->swap : ToVk(d.colorFormats[i]);
					cb[i].colorWriteMask = d.colorWrite ? 0xF : 0;
					if (d.blend[i] != Blend::Opaque)
					{
						cb[i].blendEnable = VK_TRUE; cb[i].colorBlendOp = cb[i].alphaBlendOp = VK_BLEND_OP_ADD;
						switch (d.blend[i])
						{
						case Blend::Alpha: cb[i].srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cb[i].dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; cb[i].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb[i].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; break;
						case Blend::PremultipliedAlpha: cb[i].srcColorBlendFactor = cb[i].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb[i].dstColorBlendFactor = cb[i].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; break;
						case Blend::Additive: cb[i].srcColorBlendFactor = cb[i].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb[i].dstColorBlendFactor = cb[i].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; break;
						default: cb[i].srcColorBlendFactor = cb[i].srcAlphaBlendFactor = VK_BLEND_FACTOR_DST_COLOR; cb[i].dstColorBlendFactor = cb[i].dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; break;
						}
					}
				}
				VkPipelineColorBlendStateCreateInfo cbs = {}; cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO; cbs.attachmentCount = d.colorCount; cbs.pAttachments = cb;
				VkDynamicState dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
				VkPipelineDynamicStateCreateInfo dy = {}; dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO; dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
				VkPipelineRenderingCreateInfo rci = {}; rci.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
				rci.colorAttachmentCount = d.colorCount; rci.pColorAttachmentFormats = colorFormats;
				rci.depthAttachmentFormat = d.depthFormat != Format::Unknown ? ToVk(d.depthFormat) : VK_FORMAT_UNDEFINED;
				VkGraphicsPipelineCreateInfo gp = {}; gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO; gp.pNext = &rci;
				gp.stageCount = job->fs ? 2 : 1; gp.pStages = st; gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
				gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds; gp.pColorBlendState = &cbs; gp.pDynamicState = &dy; gp.layout = r->layout;
				// (again, a few times, where it failed to initialise: MoltenVK's way of saying Apple's shader compiler
				// service dropped out - XPC_ERROR_CONNECTION_INTERRUPTED, under a burst of big pipelines at once - not that
				// the pipeline is wrong; given up on, every mesh drawn with it went missing)
				VkResult res = VK_ERROR_INITIALIZATION_FAILED;
				for (int attempt = 0; attempt < 4; attempt++)
				{
					res = vkCreateGraphicsPipelines(device, pipelineCache, 1, &gp, nullptr, &r->pipeline);
					if (res != VK_ERROR_INITIALIZATION_FAILED) break;
					std::this_thread::sleep_for(std::chrono::milliseconds(100 * (attempt + 1)));
				}
				if (res == VK_SUCCESS) Name(VK_OBJECT_TYPE_PIPELINE, (uint64_t)r->pipeline, d.debugName);
				r->state.store(res == VK_SUCCESS ? 1 : 2);
				if (res != VK_SUCCESS)
				{
					std::string vsName, fsName;
					{ std::lock_guard<std::mutex> l(shaderNamesMutex); vsName = shaderNames[job->vs]; if (job->fs) fsName = shaderNames[job->fs]; }
					fprintf(stderr, "Vulkan: pipeline '%s' failed (%d) - %s + %s, %u sample(s), %u target(s)\n", d.debugName ? d.debugName : "?", (int)res, vsName.c_str(), fsName.c_str(), (uint32_t)d.samples, (uint32_t)d.colorCount);
				}
				cFinished.fetch_add(1); cBuilt.fetch_add(1); cPending.fetch_sub(1);
				delete job;
			});
			Pipeline h; h.id = pipelines.Add(r); return h;
		}

		Pipeline VulkanDevice::CreatePipeline(const ComputePipelineDesc &d)
		{
			VkShaderModule* cs = shaders.Get(d.compute.id);
			if (!cs || !*cs) return Pipeline();
			PipelineRec* r = new PipelineRec(); r->compute = true;
			r->material = MaterialLayout(d.material); r->bindings = d.material;
			for (const BindingDesc &b : d.material) if (b.kind == BindingKind::RayScene) r->rayScene = caps.rayQuery;
			VkDescriptorSetLayout sets[3] = { drawLayout, r->material, rtLayout };
			VkPipelineLayoutCreateInfo pl = {}; pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO; pl.setLayoutCount = r->rayScene ? 3 : 2; pl.pSetLayouts = sets;
			vkCreatePipelineLayout(device, &pl, nullptr, &r->layout);
			cPending.fetch_add(1);
			const VkShaderModule module = *cs;
			Job([this, r, module]() {
				VkComputePipelineCreateInfo ci = {}; ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO; ci.layout = r->layout;
				ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module = module; ci.stage.pName = "main";
				const VkResult res = vkCreateComputePipelines(device, pipelineCache, 1, &ci, nullptr, &r->pipeline);
				r->state.store(res == VK_SUCCESS ? 1 : 2);
				cFinished.fetch_add(1); cBuilt.fetch_add(1); cPending.fetch_sub(1);
			});
			Pipeline h; h.id = pipelines.Add(r); return h;
		}

		bool VulkanDevice::PipelineReady(Pipeline p) const
		{
			PipelineRec* const* r = const_cast<VulkanDevice*>(this)->pipelines.Get(p.id);
			return r && *r && (*r)->state.load() == 1;
		}

		void VulkanDevice::Check(VkResult r, const char* where)
		{
			// A lost device draws nothing again, and every call after says so quietly: the picture stood still and the game
			// ran on behind it. Said instead - with the passes the GPU had got to, where the driver tells - and ended.
			if (r != VK_ERROR_DEVICE_LOST)
			{
				// (anything else that is no success: said, once each, so a picture that stops while the game goes on says why)
				if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
				{
					static std::set<std::string> said; static std::mutex m;
					const std::string key = std::string(where) + "#" + std::to_string((int)r);
					std::lock_guard<std::mutex> l(m);
					if (said.insert(key).second) fprintf(stderr, "Vulkan: %s returned %d\n", where, (int)r);
				}
				return;
			}
			std::string text = std::string("Vulkan: the GPU stopped (device lost) while ") + where + " - " + caps.name + "\n";
			if (nvCheckpoints)
			{
				uint32_t n = 0; vkGetQueueCheckpointDataNV(queue, &n, nullptr);
				std::vector<VkCheckpointDataNV> cp(n); for (auto &c : cp) c.sType = VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV;
				if (n) vkGetQueueCheckpointDataNV(queue, &n, cp.data());
				for (uint32_t i = 0; i < n; i++)
				{
					const char* stage = cp[i].stage == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT ? "begun" : cp[i].stage == VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT ? "finished" : "at stage";
					char line[256]; snprintf(line, sizeof(line), "  last pass %s: %s (stage 0x%x)\n", stage, cp[i].pCheckpointMarker ? (const char*)cp[i].pCheckpointMarker : "?", (unsigned)cp[i].stage);
					text += line;
				}
				if (!n) text += "  (the driver kept no checkpoint)\n";
			}
			ReportFatal(text);
		}

		void VulkanDevice::SavePipelineCache(const std::string &path)
		{
			size_t n = 0; vkGetPipelineCacheData(device, pipelineCache, &n, nullptr);
			std::vector<uint8_t> data(n); vkGetPipelineCacheData(device, pipelineCache, &n, data.data());
			if (FILE* f = fopen(path.c_str(), "wb")) { fwrite(data.data(), 1, n, f); fclose(f); }
		}

		bool VulkanDevice::RtBuffer(BufferRec &out, VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible, VkDeviceAddress* address)
		{
			out = BufferRec();
			VkBufferCreateInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bi.size = std::max<VkDeviceSize>(size, 16); bi.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
			VmaAllocationCreateInfo ac = {}; ac.usage = VMA_MEMORY_USAGE_AUTO;
			if (hostVisible) ac.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
			VmaAllocationInfo info = {};
			if (vmaCreateBuffer(vma, &bi, &ac, &out.buffer, &out.alloc, &info) != VK_SUCCESS) { out = BufferRec(); return false; }
			out.mapped = info.pMappedData; out.size = bi.size;
			if (address) { VkBufferDeviceAddressInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO; ai.buffer = out.buffer; *address = vkGetBufferDeviceAddress(device, &ai); }
			return true;
		}

		RayGeometry VulkanDevice::CreateRayGeometry(const float* positions, uint32_t vertexCount, uint32_t strideFloats, const uint32_t* indices, uint32_t indexCount)
		{
			if (!caps.rayQuery || !positions || !indices || vertexCount == 0 || indexCount < 3) return RayGeometry();
			const uint32_t triangles = indexCount / 3;
			const VkBufferUsageFlags input = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
			BufferRec vb, ib, scratch; VkDeviceAddress va = 0, ia = 0, sa = 0;
			if (!RtBuffer(vb, (VkDeviceSize)vertexCount * 12, input, true, &va) || !RtBuffer(ib, (VkDeviceSize)triangles * 12, input, true, &ia)) { RtFree(vb); RtFree(ib); return RayGeometry(); }
			float* vp = (float*)vb.mapped;
			for (uint32_t v = 0; v < vertexCount; v++) for (uint32_t k = 0; k < 3; k++) vp[(size_t)v * 3 + k] = positions[(size_t)v * strideFloats + k];
			uint32_t* ip = (uint32_t*)ib.mapped;
			for (uint32_t i = 0; i < triangles * 3; i++) ip[i] = indices[i] < vertexCount ? indices[i] : 0;     // (one past the vertices would be read: clamped)
			vmaFlushAllocation(vma, vb.alloc, 0, VK_WHOLE_SIZE); vmaFlushAllocation(vma, ib.alloc, 0, VK_WHOLE_SIZE);
			VkAccelerationStructureGeometryKHR geo = {}; geo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
			geo.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR; geo.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
			geo.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
			geo.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT; geo.geometry.triangles.vertexData.deviceAddress = va; geo.geometry.triangles.vertexStride = 12;
			geo.geometry.triangles.maxVertex = vertexCount - 1; geo.geometry.triangles.indexType = VK_INDEX_TYPE_UINT32; geo.geometry.triangles.indexData.deviceAddress = ia;
			VkAccelerationStructureBuildGeometryInfoKHR info = {}; info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
			info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR; info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
			info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR; info.geometryCount = 1; info.pGeometries = &geo;
			VkAccelerationStructureBuildSizesInfoKHR sizes = {}; sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
			vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &triangles, &sizes);
			RayGeometryRec g;
			bool ok = RtBuffer(g.storage, sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, nullptr)
				&& RtBuffer(scratch, sizes.buildScratchSize + rtScratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, &sa);
			if (ok)
			{
				VkAccelerationStructureCreateInfoKHR ac = {}; ac.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
				ac.buffer = g.storage.buffer; ac.size = sizes.accelerationStructureSize; ac.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
				ok = vkCreateAccelerationStructureKHR(device, &ac, nullptr, &g.as) == VK_SUCCESS;
			}
			if (ok)
			{
				info.dstAccelerationStructure = g.as;
				info.scratchData.deviceAddress = (sa + rtScratchAlign - 1) & ~(VkDeviceAddress)(rtScratchAlign - 1);
				VkAccelerationStructureBuildRangeInfoKHR range = {}; range.primitiveCount = triangles;
				const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
				// (built now, and waited on: a mesh is built once, before the frames that trace it)
				VkCommandBufferAllocateInfo ca = {}; ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; ca.commandPool = rtCmdPool; ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount = 1;
				VkCommandBuffer cmd = VK_NULL_HANDLE;
				std::lock_guard<std::mutex> lk(recordMutex);
				ok = vkAllocateCommandBuffers(device, &ca, &cmd) == VK_SUCCESS;
				if (ok)
				{
					VkCommandBufferBeginInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
					vkBeginCommandBuffer(cmd, &bi);
					vkCmdBuildAccelerationStructuresKHR(cmd, 1, &info, &ranges);
					vkEndCommandBuffer(cmd);
					VkFenceCreateInfo fi = {}; fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO; VkFence fence = VK_NULL_HANDLE; vkCreateFence(device, &fi, nullptr, &fence);
					VkSubmitInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
					ok = vkQueueSubmit(queue, 1, &si, fence) == VK_SUCCESS && vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS;
					vkDestroyFence(device, fence, nullptr);
					vkFreeCommandBuffers(device, rtCmdPool, 1, &cmd);
				}
			}
			RtFree(scratch); RtFree(vb); RtFree(ib);
			if (!ok) { if (g.as) vkDestroyAccelerationStructureKHR(device, g.as, nullptr); RtFree(g.storage); return RayGeometry(); }
			VkAccelerationStructureDeviceAddressInfoKHR ai = {}; ai.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR; ai.accelerationStructure = g.as;
			g.address = vkGetAccelerationStructureDeviceAddressKHR(device, &ai);
			RayGeometry h; h.id = rayGeometries.Add(g); return h;
		}

		void VulkanDevice::Destroy(RayGeometry g)
		{
			RayGeometryRec* r = rayGeometries.Get(g.id);
			if (!r) return;
			// (a scene in flight may reach it: let go once this frame is done)
			const VkAccelerationStructureKHR as = r->as; BufferRec storage = r->storage;
			frames[frame].retire.push_back([this, as, storage]() mutable { if (as) vkDestroyAccelerationStructureKHR(device, as, nullptr); RtFree(storage); });
			rayGeometries.Remove(g.id);
		}

		void VulkanDevice::SetRayScene(const RayInstance* instances, uint32_t count)
		{
			if (!caps.rayQuery) return;
			std::lock_guard<std::mutex> l(rtPendingMutex);
			rtPending.assign(instances, instances + count);
		}

		void VulkanDevice::BuildRayScene()
		{
			// (one triangle far below everything - rayNothing, made by the binder: a scene always exists, and an instance whose
			// geometry is gone keeps its place - the shaders find an instance's own data by its index)
			std::vector<RayInstance> pending;
			{ std::lock_guard<std::mutex> l(rtPendingMutex); pending = rtPending; }
			const RayInstance* instances = pending.data(); const uint32_t count = (uint32_t)pending.size();
			std::vector<VkAccelerationStructureInstanceKHR> inst;
			inst.reserve(std::max(count, 1u));
			auto add = [&](RayGeometry geometry, const float* t)
			{
				RayGeometryRec* g = rayGeometries.Get(geometry.id);
				if (!g) g = rayGeometries.Get(rayNothing.id);
				if (!g) return;
				VkAccelerationStructureInstanceKHR d = {};
				for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) d.transform.matrix[r][c] = t[r * 4 + c];
				d.mask = 0xFF; d.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR | VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR;
				d.accelerationStructureReference = g->address;
				inst.push_back(d);
			};
			for (uint32_t i = 0; i < count; i++) add(instances[i].geometry, instances[i].transform);
			if (inst.empty()) { const float id3x4[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 }; add(rayNothing, id3x4); }
			if (inst.empty()) return;
			// (this frame's slot: its last frame is done - BeginFrame waited on it)
			const uint32_t slot = frame, n = (uint32_t)inst.size();
			VkDeviceAddress instAddr = 0;
			if (rtInstances[slot].size < (VkDeviceSize)n * sizeof(VkAccelerationStructureInstanceKHR))
			{
				RtFree(rtInstances[slot]);
				if (!RtBuffer(rtInstances[slot], (VkDeviceSize)(n + n / 4 + 16) * sizeof(VkAccelerationStructureInstanceKHR), VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true, &instAddr)) return;
			}
			else { VkBufferDeviceAddressInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO; ai.buffer = rtInstances[slot].buffer; instAddr = vkGetBufferDeviceAddress(device, &ai); }
			memcpy(rtInstances[slot].mapped, inst.data(), (size_t)n * sizeof(VkAccelerationStructureInstanceKHR));
			vmaFlushAllocation(vma, rtInstances[slot].alloc, 0, VK_WHOLE_SIZE);
			VkAccelerationStructureGeometryKHR geo = {}; geo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR; geo.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
			geo.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR; geo.geometry.instances.data.deviceAddress = instAddr;
			VkAccelerationStructureBuildGeometryInfoKHR info = {}; info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
			info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR; info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
			info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR; info.geometryCount = 1; info.pGeometries = &geo;
			VkAccelerationStructureBuildSizesInfoKHR sizes = {}; sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
			vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &n, &sizes);
			if (!rtScenes[slot] || rtSceneStorage[slot].size < sizes.accelerationStructureSize)
			{
				if (rtScenes[slot]) vkDestroyAccelerationStructureKHR(device, rtScenes[slot], nullptr);
				rtScenes[slot] = VK_NULL_HANDLE; RtFree(rtSceneStorage[slot]);
				if (!RtBuffer(rtSceneStorage[slot], sizes.accelerationStructureSize + sizes.accelerationStructureSize / 4, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, nullptr)) return;
				VkAccelerationStructureCreateInfoKHR ac = {}; ac.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
				ac.buffer = rtSceneStorage[slot].buffer; ac.size = rtSceneStorage[slot].size; ac.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
				if (vkCreateAccelerationStructureKHR(device, &ac, nullptr, &rtScenes[slot]) != VK_SUCCESS) { rtScenes[slot] = VK_NULL_HANDLE; return; }
				// (its set names the structure: written again whenever it is a new one)
				VkWriteDescriptorSetAccelerationStructureKHR asw = {}; asw.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
				asw.accelerationStructureCount = 1; asw.pAccelerationStructures = &rtScenes[slot];
				VkWriteDescriptorSet w = {}; w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w.pNext = &asw; w.dstSet = rtSets[slot]; w.dstBinding = 0; w.descriptorCount = 1;
				w.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
				vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
			}
			VkDeviceAddress sa = 0;
			if (rtScratch[slot].size < sizes.buildScratchSize + rtScratchAlign)
			{
				RtFree(rtScratch[slot]);
				if (!RtBuffer(rtScratch[slot], (sizes.buildScratchSize + rtScratchAlign) * 5 / 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, &sa)) return;
			}
			else { VkBufferDeviceAddressInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO; ai.buffer = rtScratch[slot].buffer; sa = vkGetBufferDeviceAddress(device, &ai); }
			info.dstAccelerationStructure = rtScenes[slot];
			info.scratchData.deviceAddress = (sa + rtScratchAlign - 1) & ~(VkDeviceAddress)(rtScratchAlign - 1);
			VkAccelerationStructureBuildRangeInfoKHR range = {}; range.primitiveCount = n;
			const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
			VkCommandBuffer cmd = rtCmds[slot];
			vkResetCommandBuffer(cmd, 0);
			VkCommandBufferBeginInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			vkBeginCommandBuffer(cmd, &bi);
			vkCmdBuildAccelerationStructuresKHR(cmd, 1, &info, &ranges);
			// (built before what traces it reads it - the frame's lists, after this in the same submit)
			VkMemoryBarrier mb = {}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
			mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR; mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
			vkEndCommandBuffer(cmd);
			rtQueued[slot] = true;
			rtBuiltOn[slot] = frameNumber;
		}

		BindGroup VulkanDevice::CreateBindGroup(Pipeline layoutOf, const BindGroupEntry* e, uint32_t count)
		{
			PipelineRec** r = pipelines.Get(layoutOf.id);
			if (!r || !*r) return BindGroup();
			VkDescriptorSetAllocateInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO; ai.descriptorPool = descPool; ai.descriptorSetCount = 1; ai.pSetLayouts = &(*r)->material;
			VkDescriptorSet set = VK_NULL_HANDLE;
			const VkResult allocated = vkAllocateDescriptorSets(device, &ai, &set);
			if (allocated != VK_SUCCESS || set == VK_NULL_HANDLE)
			{
				fprintf(stderr, "Vulkan: a bind group for '%s' could not be made (%d)\n", (*r)->name.c_str(), (int)allocated);
				return BindGroup();
			}
			std::vector<VkWriteDescriptorSet> ws(count); std::vector<VkDescriptorImageInfo> ii(count); std::vector<VkDescriptorBufferInfo> bi(count);
			for (uint32_t i = 0; i < count; i++)
			{
				ws[i] = VkWriteDescriptorSet(); ws[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; ws[i].dstSet = set; ws[i].dstBinding = e[i].binding; ws[i].descriptorCount = 1;
				if (TextureRec* t = textures.Get(e[i].texture.id)) { ii[i] = { VK_NULL_HANDLE, t->view, IsDepth(t->desc.format) ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL }; ws[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; ws[i].pImageInfo = &ii[i]; }
				else if (VkSampler* s = samplers.Get(e[i].sampler.id)) { ii[i] = { *s, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED }; ws[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; ws[i].pImageInfo = &ii[i]; }
				else if (BufferRec* b = buffers.Get(e[i].buffer.id))
				{
					// (as the pipeline said: a storage buffer was written as a uniform one before, whatever it was)
					VkDescriptorType t = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
					for (const BindingDesc &bd : (*r)->bindings)
						if (bd.binding == e[i].binding)
						{
							const bool storage = bd.kind == BindingKind::StorageRead || bd.kind == BindingKind::StorageReadWrite;
							t = storage ? (bd.dynamic ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) : (bd.dynamic ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
						}
					bi[i] = { b->buffer, e[i].offset, e[i].size ? e[i].size : VK_WHOLE_SIZE }; ws[i].descriptorType = t; ws[i].pBufferInfo = &bi[i];
				}
			}
			vkUpdateDescriptorSets(device, count, ws.data(), 0, nullptr);
			BindGroup h; h.id = groups.Add(set); return h;
		}

		int VulkanDevice::TimedPass(const char* name)
		{
			std::lock_guard<std::mutex> l(timingMutex);
			Frame &f = frames[frame];
			if (!caps.timestamps || f.names.size() >= kTimedPasses) return -1;
			f.names.push_back(name ? name : "pass");
			return (int)f.names.size() - 1;
		}

		void VulkanDevice::BeginFrame()
		{
			// (begun again before it was presented - a second view drawn ahead of the frame's own, a scope's: the same frame)
			if (frameOpen) return;
			frameOpen = true;
			frame = (frame + 1) % kFrames;
			Frame &f = frames[frame];
			// (the frame this slot last held, done: its fence - two frames behind, so no wait in a steady state)
			// (a wait for the GPU, told the profiler as one: perf.log's "waited" - a frame the GPU holds up said nothing of it)
			{
				const std::chrono::steady_clock::time_point w0 = std::chrono::steady_clock::now();
				Check(vkWaitForFences(device, 1, &f.fence, VK_TRUE, UINT64_MAX), "waiting for a frame");
				const double w = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count();
				FrameProfiler::NoteDisplayWait(w);
				std::lock_guard<std::mutex> l(statsMutex); stats.waitedGpuMs += w;
			}
			for (std::function<void()> &r : f.retire) r();
			f.retire.clear();
			if (f.timed && !f.names.empty())
			{
				std::vector<uint64_t> ts(f.names.size() * 2);
				if (vkGetQueryPoolResults(device, f.queries, 0, (uint32_t)ts.size(), ts.size() * 8, ts.data(), 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
				{
					std::lock_guard<std::mutex> l(statsMutex);
					gpuStats.frame = frameNumber >= kFrames ? frameNumber - kFrames : 0; gpuStats.passes.clear(); gpuStats.gpuMs = 0.0;
					uint64_t first = UINT64_MAX, last = 0;
					for (size_t i = 0; i < f.names.size(); i++) if (ts[i * 2 + 1] >= ts[i * 2]) { first = std::min(first, ts[i * 2]); last = std::max(last, ts[i * 2 + 1]); }
					gpuStats.gpuSpanMs = last > first ? (last - first) * (double)timestampPeriod * 1e-6 : 0.0;
					for (size_t i = 0; i < f.names.size(); i++)
					{
						FrameStats::Pass p; p.name = f.names[i]; p.gpuMs = ts[i * 2 + 1] > ts[i * 2] ? (ts[i * 2 + 1] - ts[i * 2]) * (double)timestampPeriod * 1e-6 : 0.0;
						// (the time since the pass before it, in none: compute, copies, waits - under "+" and the pass it led to)
						if (i > 0 && ts[i * 2] > ts[i * 2 - 1])
						{
							FrameStats::Pass g; g.name = "+" + (p.name.empty() ? std::string("end") : p.name); g.gpuMs = (ts[i * 2] - ts[i * 2 - 1]) * (double)timestampPeriod * 1e-6;
							if (g.gpuMs >= 0.005) { gpuStats.passes.push_back(g); gpuStats.gpuMs += g.gpuMs; }
						}
						if (p.name.empty()) continue;
						gpuStats.passes.push_back(p); gpuStats.gpuMs += p.gpuMs;
					}
				}
			}
			f.names.clear(); f.timed = false;
			for (VkCommandPool p : f.pools) vkResetCommandPool(device, p, 0);
			f.used = 0;
			{
				std::lock_guard<std::mutex> l(statsMutex);
				stats.draws = cDraws.exchange(0); stats.skippedDraws = cSkipped.exchange(0); stats.pipelineChanges = cPipelines.exchange(0);
				stats.bindGroupChanges = cBindGroups.exchange(0); stats.dispatches = cDispatches.exchange(0);
				stats.pipelinesFinished = cFinished.exchange(0); stats.pipelinesPending = cPending.load();
				stats.drawDataBytes = std::min<uint64_t>(frameCursor.load(), kDrawDataBytes);
			}
			frameNumber++;
			frameBase = (uint64_t)frame * kDrawDataBytes; frameCursor.store(0);
			haveImage = false; f.acquireWaited = false;
			std::lock_guard<std::mutex> l(recordMutex); uploadsOpen = true;
		}

		CommandList* VulkanDevice::NewCommandList(const char* name)
		{
			std::lock_guard<std::mutex> l(recordMutex);
			Frame &f = frames[frame];
			VulkanCommandList* c = new VulkanCommandList(); c->dev = this; c->cmd = FrameCommandBuffer(); if (name) c->group = name;
			if (caps.timestamps && !f.timed) { vkCmdResetQueryPool(c->cmd, f.queries, 0, kTimedPasses * 2); f.timed = true;
				// (the frame's start on the GPU: what comes before its first pass counted too)
				const int at = TimedPass("");
				if (at >= 0) { vkCmdWriteTimestamp2(c->cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, f.queries, at * 2); vkCmdWriteTimestamp2(c->cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, f.queries, at * 2 + 1); }
			}
			lists.push_back(c);
			return c;
		}

		void VulkanDevice::CloseUploads(Frame &f)
		{
			if (!f.uploads) return;
			VkMemoryBarrier2 mb = {}; mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
			mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
			mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
			VkDependencyInfo d = {}; d.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO; d.memoryBarrierCount = 1; d.pMemoryBarriers = &mb;
			vkCmdPipelineBarrier2(f.uploads, &d);
			vkEndCommandBuffer(f.uploads);
			f.pending.insert(f.pending.begin(), f.uploads);
			f.uploads = VK_NULL_HANDLE;
		}

		VkCommandBuffer VulkanDevice::FrameCommandBuffer()
		{
			Frame &f = frames[frame];
			if (f.used >= f.cmds.size())
			{
				VkCommandPoolCreateInfo cp = {}; cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cp.queueFamilyIndex = family; cp.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
				VkCommandPool pool; vkCreateCommandPool(device, &cp, nullptr, &pool); f.pools.push_back(pool);
				VkCommandBufferAllocateInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; ai.commandPool = pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
				VkCommandBuffer c; vkAllocateCommandBuffers(device, &ai, &c); f.cmds.push_back(c);
			}
			VkCommandBuffer cmd = f.cmds[f.used++];
			VkCommandBufferBeginInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			vkBeginCommandBuffer(cmd, &bi);
			return cmd;
		}

		void VulkanDevice::Submit(CommandList* const* l, uint32_t count)
		{
			// (closed, in order, for the frame's one submit - Flush)
			Frame &f = frames[frame];
			for (uint32_t i = 0; i < count; i++)
			{
				VulkanCommandList* c = static_cast<VulkanCommandList*>(l[i]);
				c->EndPass();
				cDraws += c->lDraws; cSkipped += c->lSkipped; cPipelines += c->lPipelines; cBindGroups += c->lBindGroups; cDispatches += c->lDispatches;
				vkEndCommandBuffer(c->cmd);
				f.pending.push_back(c->cmd);
				delete c;
			}
			lists.clear();
		}

		void VulkanDevice::Flush()
		{
			Frame &f = frames[frame];
			std::lock_guard<std::mutex> lk(recordMutex);
			uploadsOpen = false;     // (what comes after goes in a submit of its own - Upload)
			if (f.pending.empty() && !f.uploads) return;
			// (this frame's ray scene, built ahead of the lists that trace it)
			CloseUploads(f);
			if (rtQueued[frame]) { f.pending.insert(f.pending.begin(), rtCmds[frame]); rtQueued[frame] = false; }
			// After the frame's lists: its test capture (PYROS_SHOT=<file.png>: the frame as it is shown),
			// and the backbuffer handed to presentation
			if (haveImage)
			{
				VkCommandBuffer cmd = FrameCommandBuffer();
				TextureRec &back = *textures.Get(swapTextures[imageIndex]);
				// (PYROS_SHOT_COUNT=n / PYROS_SHOT_EVERY=k: n frames from it on, every k-th - <file>_1.png ... - as Metal's)
				static const uint64_t shotCount = getenv("PYROS_SHOT_COUNT") ? std::max<uint64_t>(1, (uint64_t)atoll(getenv("PYROS_SHOT_COUNT"))) : 1;
				static const uint64_t shotEvery = getenv("PYROS_SHOT_EVERY") ? std::max<uint64_t>(1, (uint64_t)atoll(getenv("PYROS_SHOT_EVERY"))) : 1;
				// (or a picture the game asked for - RequestScreenshot: this frame, under the name it gave)
				std::string asked;
				{ std::lock_guard<std::mutex> lk(shotMutex); asked.swap(shotRequest); }
				const bool shotNow = !asked.empty() || (getenv("PYROS_SHOT") && frameNumber >= ShotFrame() && frameNumber < ShotFrame() + shotCount * shotEvery && (frameNumber - ShotFrame()) % shotEvery == 0);
				if (shotNow && !shotBuffer.buffer)
				{
					shotName = asked.empty() ? getenv("PYROS_SHOT") : asked;
					if (asked.empty() && shotCount > 1) { const size_t dot = shotName.rfind('.'); shotName = (dot == std::string::npos ? shotName : shotName.substr(0, dot)) + "_" + std::to_string((frameNumber - ShotFrame()) / shotEvery + 1) + ".png"; }
					shotW = back.desc.width; shotH = back.desc.height;
					VkBufferCreateInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bi.size = (VkDeviceSize)shotW * shotH * (hdrOutput ? 8 : 4); bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
					VmaAllocationCreateInfo ac = {}; ac.usage = VMA_MEMORY_USAGE_AUTO; ac.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
					VmaAllocationInfo info = {};
					if (vmaCreateBuffer(vma, &bi, &ac, &shotBuffer.buffer, &shotBuffer.alloc, &info) == VK_SUCCESS)
					{
						shotBuffer.mapped = info.pMappedData;
						Transition(cmd, back, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
						VkBufferImageCopy region = {}; region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; region.imageSubresource.layerCount = 1;
						region.imageExtent = { shotW, shotH, 1 };
						vkCmdCopyImageToBuffer(cmd, back.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shotBuffer.buffer, 1, &region);
					}
				}
				Transition(cmd, back, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
				if (f.timed)
				{
					const int at = TimedPass("");
					if (at >= 0) { vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.queries, at * 2); vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.queries, at * 2 + 1); }
				}
				vkEndCommandBuffer(cmd);
				f.pending.push_back(cmd);
			}
			VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			VkSubmitInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
			si.commandBufferCount = (uint32_t)f.pending.size(); si.pCommandBuffers = f.pending.data();
			if (haveImage)
			{
				if (!f.acquireWaited) { si.waitSemaphoreCount = 1; si.pWaitSemaphores = &f.acquired; si.pWaitDstStageMask = &wait; }
				si.signalSemaphoreCount = 1; si.pSignalSemaphores = &renderDone[imageIndex];
			}
			vkResetFences(device, 1, &f.fence);
			Check(vkQueueSubmit(queue, 1, &si, f.fence), "submitting the frame");
			f.pending.clear(); f.acquireWaited = false;
			if (shotBuffer.buffer && !shotWritten)
			{
				// (the copy done: its pixels, BGRA or RGBA as the swapchain is, written out)
				vkWaitForFences(device, 1, &f.fence, VK_TRUE, UINT64_MAX);
				vmaInvalidateAllocation(vma, shotBuffer.alloc, 0, VK_WHOLE_SIZE);
				std::vector<uint8_t> px((size_t)shotW * shotH * 4);
				const uint8_t* p = (const uint8_t*)shotBuffer.mapped;
				const bool bgra = swapFormat == VK_FORMAT_B8G8R8A8_SRGB || swapFormat == VK_FORMAT_B8G8R8A8_UNORM;
				if (hdrOutput) HalfToSrgb8((const uint16_t*)p, px.data(), (size_t)shotW * shotH);     // (half floats: written as SDR)
				else for (size_t k = 0; k < (size_t)shotW * shotH; k++) { px[k * 4] = bgra ? p[k * 4 + 2] : p[k * 4]; px[k * 4 + 1] = p[k * 4 + 1]; px[k * 4 + 2] = bgra ? p[k * 4] : p[k * 4 + 2]; px[k * 4 + 3] = 255; }
				WritePng(shotName.c_str(), px.data(), shotW, shotH);
				// (the next of a series: its own buffer again)
				vmaDestroyBuffer(vma, shotBuffer.buffer, shotBuffer.alloc); shotBuffer = BufferRec();
				shotWritten = false;
			}
		}

		void VulkanDevice::SubmitPending()
		{
			Frame &f = frames[frame];
			std::lock_guard<std::mutex> lk(recordMutex);
			if (f.pending.empty() && !f.uploads) return;
			VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			VkSubmitInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
			si.commandBufferCount = (uint32_t)f.pending.size(); si.pCommandBuffers = f.pending.data();
			// (they may draw on the frame's image: its acquire waited on here, once)
			if (haveImage && !f.acquireWaited) { si.waitSemaphoreCount = 1; si.pWaitSemaphores = &f.acquired; si.pWaitDstStageMask = &wait; f.acquireWaited = true; }
			CloseUploads(f);
			si.commandBufferCount = (uint32_t)f.pending.size(); si.pCommandBuffers = f.pending.data();
			Check(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE), "submitting");
			f.pending.clear();
		}

		bool VulkanDevice::ReadTexture(Texture t, std::vector<uint8_t> &out)
		{
			TextureRec* r = textures.Get(t.id);
			if (!r || !r->image) return false;
			const uint32_t bpt = BytesPerTexel(r->desc.format);
			if (!bpt || !(r->desc.usage & TexCopySrc) || r->desc.samples > 1) return false;     // (copied out: made with TexCopySrc)
			const uint32_t w = r->desc.width, h = r->desc.height;
			// What the frame drew so far first (the copy's barrier orders it after them on the queue)
			SubmitPending();
			VkBufferCreateInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bi.size = (VkDeviceSize)w * h * bpt; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
			VmaAllocationCreateInfo ac = {}; ac.usage = VMA_MEMORY_USAGE_AUTO; ac.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
			VmaAllocationInfo info = {};
			VkBuffer buffer = VK_NULL_HANDLE; VmaAllocation alloc = VK_NULL_HANDLE;
			if (vmaCreateBuffer(vma, &bi, &ac, &buffer, &alloc, &info) != VK_SUCCESS) return false;
			const VkImageLayout was = r->layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : r->layout;
			OneShot([&](VkCommandBuffer cmd) {
				Transition(cmd, *r, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
				VkBufferImageCopy region = {}; region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; region.imageSubresource.layerCount = 1;
				region.imageExtent = { w, h, 1 };
				vkCmdCopyImageToBuffer(cmd, r->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
				Transition(cmd, *r, was);
			});
			vmaInvalidateAllocation(vma, alloc, 0, VK_WHOLE_SIZE);
			const uint8_t* p = (const uint8_t*)info.pMappedData;
			out.assign(p, p + (size_t)w * h * bpt);
			vmaDestroyBuffer(vma, buffer, alloc);
			return true;
		}

		bool VulkanDevice::ReadTextures(const Texture* ts, const uint32_t count, std::vector<std::vector<uint8_t> > &out)
		{
			out.assign(count, std::vector<uint8_t>());
			SubmitPending();
			struct Staging { VkBuffer buffer = VK_NULL_HANDLE; VmaAllocation alloc = VK_NULL_HANDLE; VmaAllocationInfo info = {}; size_t size = 0; };
			std::vector<Staging> st(count);
			bool ok = true;
			for (uint32_t i = 0; i < count && ok; i++)
			{
				TextureRec* r = textures.Get(ts[i].id);
				const uint32_t bpt = r ? BytesPerTexel(r->desc.format) : 0;
				if (!r || !r->image || !bpt || !(r->desc.usage & TexCopySrc) || r->desc.samples > 1) { ok = false; break; }
				st[i].size = (size_t)r->desc.width * r->desc.height * bpt;
				VkBufferCreateInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bi.size = (VkDeviceSize)st[i].size; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
				VmaAllocationCreateInfo ac = {}; ac.usage = VMA_MEMORY_USAGE_AUTO; ac.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
				if (vmaCreateBuffer(vma, &bi, &ac, &st[i].buffer, &st[i].alloc, &st[i].info) != VK_SUCCESS) ok = false;
			}
			if (ok)
				// (every copy in one command buffer - one wait for them all)
				OneShot([&](VkCommandBuffer cmd) {
					for (uint32_t i = 0; i < count; i++)
					{
						TextureRec* r = textures.Get(ts[i].id);
						const VkImageLayout was = r->layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : r->layout;
						Transition(cmd, *r, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
						VkBufferImageCopy region = {}; region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; region.imageSubresource.layerCount = 1;
						region.imageExtent = { r->desc.width, r->desc.height, 1 };
						vkCmdCopyImageToBuffer(cmd, r->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, st[i].buffer, 1, &region);
						Transition(cmd, *r, was);
					}
				});
			for (uint32_t i = 0; i < count; i++)
			{
				if (!st[i].buffer) continue;
				if (ok) { vmaInvalidateAllocation(vma, st[i].alloc, 0, VK_WHOLE_SIZE); const uint8_t* p = (const uint8_t*)st[i].info.pMappedData; out[i].assign(p, p + st[i].size); }
				vmaDestroyBuffer(vma, st[i].buffer, st[i].alloc);
			}
			return ok;
		}

		uint64_t VulkanDevice::ReadTexturesLater(const Texture* ts, const uint32_t count)
		{
			// (ReadTextures' copies, in a command buffer of their own with a fence - asked after, not waited for)
			SubmitPending();
			LaterRead l; l.staging.resize(count);
			bool ok = true;
			for (uint32_t i = 0; i < count && ok; i++)
			{
				TextureRec* r = textures.Get(ts[i].id);
				const uint32_t bpt = r ? BytesPerTexel(r->desc.format) : 0;
				if (!r || !r->image || !bpt || !(r->desc.usage & TexCopySrc) || r->desc.samples > 1) { ok = false; break; }
				l.staging[i].size = (size_t)r->desc.width * r->desc.height * bpt;
				VkBufferCreateInfo bi = {}; bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; bi.size = (VkDeviceSize)l.staging[i].size; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
				VmaAllocationCreateInfo ac = {}; ac.usage = VMA_MEMORY_USAGE_AUTO; ac.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
				if (vmaCreateBuffer(vma, &bi, &ac, &l.staging[i].buffer, &l.staging[i].alloc, &l.staging[i].info) != VK_SUCCESS) ok = false;
			}
			if (!ok)
			{
				for (LaterStaging &b : l.staging) if (b.buffer) vmaDestroyBuffer(vma, b.buffer, b.alloc);
				return 0;
			}
			VkCommandPoolCreateInfo cp = {}; cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO; cp.queueFamilyIndex = family; cp.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
			vkCreateCommandPool(device, &cp, nullptr, &l.pool);
			VkCommandBufferAllocateInfo ai = {}; ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO; ai.commandPool = l.pool; ai.commandBufferCount = 1; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			VkCommandBuffer cmd; vkAllocateCommandBuffers(device, &ai, &cmd);
			VkCommandBufferBeginInfo cbi = {}; cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO; cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			vkBeginCommandBuffer(cmd, &cbi);
			for (uint32_t i = 0; i < count; i++)
			{
				TextureRec* r = textures.Get(ts[i].id);
				const VkImageLayout was = r->layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : r->layout;
				Transition(cmd, *r, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
				VkBufferImageCopy region = {}; region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; region.imageSubresource.layerCount = 1;
				region.imageExtent = { r->desc.width, r->desc.height, 1 };
				vkCmdCopyImageToBuffer(cmd, r->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, l.staging[i].buffer, 1, &region);
				Transition(cmd, *r, was);
			}
			vkEndCommandBuffer(cmd);
			VkFenceCreateInfo fi = {}; fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO; vkCreateFence(device, &fi, nullptr, &l.fence);
			VkSubmitInfo si = {}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
			{ std::lock_guard<std::mutex> lk(recordMutex); vkQueueSubmit(queue, 1, &si, l.fence); }
			vkLater[++laterNext] = l;
			return laterNext;
		}

		bool VulkanDevice::ReadTexturesDone(const uint64_t ticket, std::vector<std::vector<uint8_t> > &out)
		{
			std::map<uint64_t, LaterRead>::iterator i = vkLater.find(ticket);
			if (i == vkLater.end() || vkGetFenceStatus(device, i->second.fence) != VK_SUCCESS) return false;
			out.assign(i->second.staging.size(), std::vector<uint8_t>());
			for (size_t k = 0; k < i->second.staging.size(); k++)
			{
				LaterStaging &b = i->second.staging[k];
				vmaInvalidateAllocation(vma, b.alloc, 0, VK_WHOLE_SIZE);
				const uint8_t* p = (const uint8_t*)b.info.pMappedData; out[k].assign(p, p + b.size);
				vmaDestroyBuffer(vma, b.buffer, b.alloc);
			}
			vkDestroyFence(device, i->second.fence, nullptr); vkDestroyCommandPool(device, i->second.pool, nullptr);
			vkLater.erase(i);
			return true;
		}

		Texture VulkanDevice::AcquireBackbuffer()
		{
			// (one a frame: a second pass over it - an editor's panels over its views - draws on the same, what it holds kept)
			if (haveImage) { Texture h; h.id = swapTextures[imageIndex]; return h; }
			// (out of date since the last present: made again here, at a frame's start, nothing of the old in hand)
			if (swapchainStale) { swapchainStale = false; if (!CreateSwapchain()) { fprintf(stderr, "Vulkan: the window's images could not be made again\n"); return Texture(); } }
			Frame &f = frames[frame];
			const std::chrono::steady_clock::time_point a0 = std::chrono::steady_clock::now();
			VkResult r = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &imageIndex);
			{
				const double w = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a0).count();
				FrameProfiler::NoteDisplayWait(w);
				std::lock_guard<std::mutex> l(statsMutex); stats.waitedImageMs += w;
			}
			Check(r, "acquiring the window's image");
			if (r == VK_ERROR_OUT_OF_DATE_KHR) { if (!CreateSwapchain()) fprintf(stderr, "Vulkan: the window's images could not be made again\n"); return Texture(); }
			if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return Texture();
			haveImage = true;
			TextureRec* t = textures.Get(swapTextures[imageIndex]);
			t->layout = VK_IMAGE_LAYOUT_UNDEFINED;          // (its last contents are not wanted)
			Texture h; h.id = swapTextures[imageIndex]; return h;
		}

		// Frames shown evenly apart. A game's frames do not cost the same - a mirror drawn in one and not the next - and shown
		// as each was ready they came 5, 5, 9 ms apart: read as a stutter however many there are a second. One that is early
		// waits here for its turn, the average interval after the last (a little less, so that it only ever follows the game's
		// own pace); the next is being made meanwhile, on the game's thread. Only on a render thread, where nothing is held
		// up by it. PYROS_NO_PACING: none
		void VulkanDevice::PacePresent()
		{
			static const TestSwitch off("PYROS_NO_PACING");
			typedef std::chrono::steady_clock Clock;
			const Clock::time_point ready = Clock::now();
			const double gap = std::chrono::duration<double, std::milli>(ready - lastReady).count();
			lastReady = ready;
			if (gap > 60.0 || gap <= 0.0) { paceMs = 0.0; lastShown = ready; return; }     // (a load, a stall: from here again)
			paceMs = paceMs <= 0.0 ? gap : paceMs + (std::min(gap, paceMs * 2.0) - paceMs) * 0.06;
			if (!off.On() && pacing)
			{
				const Clock::time_point turn = lastShown + std::chrono::microseconds((long long)(paceMs * 0.975 * 1000.0));
				// (never held long: half a frame, 6 ms)
				const Clock::time_point most = ready + std::chrono::microseconds((long long)(std::min(paceMs * 0.5, 6.0) * 1000.0));
				Clock::time_point until = std::min(turn, most);
				// (and never so long that the GPU runs dry: it draws this frame once it is done with the one before, and the
				// next takes the processor this long from here to hand over. Held for its turn, a frame that left the GPU
				// waiting set the pace of those after it: up to a tenth of the frame rate, gone in waiting. Only while the game
				// itself stands waiting for this thread: with its own work still to do the GPU runs dry whatever is done here,
				// and the frame let go at once came 3 and 6 ms apart for nothing)
				const VkFence before = frames[(frame + 1) % kFrames].fence;
				double gpuMs = 0.0; { std::lock_guard<std::mutex> l(statsMutex); gpuMs = gpuStats.gpuSpanMs; }
				paceGpuMs = gpuMs <= 0.0 ? 0.0 : paceGpuMs <= 0.0 ? gpuMs : paceGpuMs + (gpuMs - paceGpuMs) * 0.1;
				bool drawing = false;
				while (Clock::now() < until)
				{
					if (!drawing && paceGpuMs > 0.0 && hostWaits.load(std::memory_order_relaxed) && vkGetFenceStatus(device, before) == VK_SUCCESS)
					{
						drawing = true;
						until = std::min(until, Clock::now() + std::chrono::microseconds((long long)(std::max(0.0, paceGpuMs - paceLeadMs * 1.15 - 0.15) * 1000.0)));
						continue;
					}
					std::this_thread::yield();
				}
			}
			const Clock::time_point shown = Clock::now();
			const double d = std::chrono::duration<double, std::milli>(shown - lastShown).count();
			{
				std::lock_guard<std::mutex> l(statsMutex);
				stats.waitedTurnMs += std::chrono::duration<double, std::milli>(shown - ready).count();
				if (lastGap > 0.0) { stats.shownFrames++; stats.shownUneven += std::fabs(d - lastGap); if (std::fabs(d - lastGap) > 0.35 * paceMs) stats.shownJerks++; }
			}
			lastGap = d; lastShown = shown;
			{ std::lock_guard<std::mutex> l(statsMutex); waitedAtShown = stats.waitedGpuMs + stats.waitedImageMs; }
		}

		void VulkanDevice::Present()
		{
			FrameProfiler::Instance().Counter("GPU.uploads", (double)stagedUploads); stagedUploads = 0;
			FrameProfiler::Instance().Counter("GPU.MemTakenMb", (double)g_memoryTaken.exchange(0) / 1048576.0);
			FrameProfiler::Instance().Counter("GPU.MemTakenMs", (double)g_memoryMicros.exchange(0) / 1000.0);
			// (how long the processor took from the last frame shown to this one's lists handed over, its waits left out: PacePresent)
			{
				const double since = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - lastShown).count();
				std::lock_guard<std::mutex> l(statsMutex);
				const double lead = std::max(0.0, since - (stats.waitedGpuMs + stats.waitedImageMs - waitedAtShown));
				if (lead < 60.0) paceLeadMs = paceLeadMs <= 0.0 ? lead : paceLeadMs + (lead - paceLeadMs) * (lead > paceLeadMs ? 0.25 : 0.05);
			}
			Flush();     // (the frame's lists, at once)
			ReapShots(false);
			frameOpen = false;
			if (!haveImage) return;
			VkPresentInfoKHR pi = {}; pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
			pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &renderDone[imageIndex];
			pi.swapchainCount = 1; pi.pSwapchains = &swapchain; pi.pImageIndices = &imageIndex;
			VkResult r;
			PacePresent();
			{
				const std::chrono::steady_clock::time_point p0 = std::chrono::steady_clock::now();
				std::lock_guard<std::mutex> lk(recordMutex); r = vkQueuePresentKHR(queue, &pi);
				FrameProfiler::NoteDisplayWait(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p0).count());
			}
			Check(r, "presenting");
			if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) swapchainStale = true;     // (made again before the next acquire)
			haveImage = false;
			// (new pipelines written out, once none is being built - looked at every few seconds)
			if (++cacheFrames >= 300)
			{
				cacheFrames = 0;
				const uint32_t built = cBuilt.load();
				// (on a thread of its own - the cache may be read while pipelines are made and used: read from the driver and
				// written to the disk here, it held the frame just shown, and so the next, 17 to 29 ms, each time something
				// not seen before had come into the picture. How long it took goes to the log)
				if (built != cacheSavedAt && cPending.load() == 0 && !cachePath.empty() && !cacheSaving.load())
				{
					cacheSavedAt = built;
					if (cacheSaver.joinable()) cacheSaver.join();     // (done: cacheSaving says so)
					cacheSaving = true;
					cacheSaver = std::thread([this, built]() {
						const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
						const std::string tmpPath = cachePath + ".new";
						SavePipelineCache(tmpPath);
						remove(cachePath.c_str()); rename(tmpPath.c_str(), cachePath.c_str());
						fprintf(stderr, "[vulkan] the pipelines kept on disk, %u built so far: %.1f ms, off the frame\n", built,
							std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
						cacheSaving = false;
					});
				}
			}
		}

		const FrameStats &VulkanDevice::LastFrameStats()
		{
			std::lock_guard<std::mutex> l(statsMutex);
			stats.frame = gpuStats.frame; stats.passes = gpuStats.passes; stats.gpuMs = gpuStats.gpuMs; stats.gpuSpanMs = gpuStats.gpuSpanMs;
			return stats;
		}
	}

	Device* CreateVulkanDevice(const SurfaceSource &surface)
	{
		VulkanDevice* d = new VulkanDevice();
		if (!d->Init(surface)) { delete d; return nullptr; }
		return d;
	}

} }
