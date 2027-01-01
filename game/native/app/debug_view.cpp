#include "debug_view.hpp"
#include "canvas.hpp"

#include <imgui.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace openbus::app {
namespace {
constexpr auto view_flags =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
    ImGuiWindowFlags_NoBringToFrontOnFocus;
constexpr auto capabilities = ImGuiBackendFlags_RendererHasTextures |
                              ImGuiBackendFlags_RendererHasVtxOffset;
constexpr ImTextureID first_atlas = ImTextureID{1} << 32;

ImVec4 color(render::Color value) {
  return {value[0], value[1], value[2], value[3]};
}

void heading(const char *title, const char *key, float offset) {
  ImGui::TextColored(color(theme::accent), "%s", title);
  ImGui::SameLine(offset);
  ImGui::TextColored(color(theme::muted), "%s", key);
  ImGui::Separator();
}

void renderer(const render::Frame &frame, const DebugView::Readings &info,
              float scale) {
  const auto &stats = info.last;
  const auto mirrors = frame.mirrors.size();
  // Keep the top two route rows and the speed-limit sign unobstructed.
  const float top = info.services ? 209.f : 165.f;
  const float room =
      std::min(138.f, static_cast<float>(frame.height) / scale - 377 - top);
  const float edge =
      scale * std::min(room, 420.f / static_cast<float>(
                                         std::max(mirrors, std::size_t{1})) -
                                 6.f);
  ImGui::SetNextWindowPos({22 * scale, top * scale});
  ImGui::SetNextWindowSize(
      {448 * scale, 166 * scale + (mirrors ? edge + 25 * scale : 0)});
  if (ImGui::Begin("Renderer", nullptr, view_flags)) {
    heading("Renderer", "F9", 410 * scale);
    if (info.fps > 0)
      ImGui::Text("%.0f fps    Tick %d", info.fps, info.tick);
    else
      ImGui::Text("Tick         %d", info.tick);
    ImGui::SameLine(226 * scale);
    ImGui::Text("Road users   %zu", info.agents);
    ImGui::Text("Visible      %zu", stats.visible);
    ImGui::SameLine(226 * scale);
    ImGui::Text("Culled       %zu", stats.culled);
    ImGui::Text("Draws        %zu", stats.calls);
    ImGui::SameLine(226 * scale);
    ImGui::Text("Triangles    %zu", stats.triangles);
    ImGui::Text("Textures     %zu", stats.textures);
    ImGui::SameLine(226 * scale);
    ImGui::TextColored(
        color(stats.missing_textures ? theme::warning : theme::text),
        "Missing      %zu", stats.missing_textures);
    ImGui::Text("Mirrors      %zu / %zu", stats.mirrors, mirrors);
    ImGui::SameLine(226 * scale);
    ImGui::Text("Triangles    %zu", stats.mirror_triangles);
    for (std::size_t i = 0; i < mirrors && edge >= 1; ++i) {
      if (i)
        ImGui::SameLine(0, 6 * scale);
      ImGui::BeginGroup();
      ImGui::Image(ImTextureRef(ImTextureID{i + 1}), {edge, edge});
      if (edge >= 80 * scale)
        ImGui::TextColored(color(theme::muted), "Mirror %zu", i);
      ImGui::EndGroup();
    }
  }
  ImGui::End();
}

void pressure(const char *label, float bar) {
  if (bar < 0)
    ImGui::TextDisabled("%s     --", label);
  else
    ImGui::Text("%s     %.1f bar", label, bar);
}

void intervals(const FrameHistory &history, float p95, float scale) {
  const auto start = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = 68 * scale;
  const float bottom = start.y + height;
  const float range = std::max(1.f, std::ceil(p95 * 1.25f));
  const float step = width / static_cast<float>(history.elapsed.size());
  ImGui::Dummy({width, height});
  auto *list = ImGui::GetWindowDrawList();
  list->AddRectFilled(start, {start.x + width, bottom},
                      ImGui::GetColorU32(ImGuiCol_FrameBg));
  for (float guide : {1.f, 1000.f / 60, 1000.f / 30}) {
    if (guide >= range)
      continue;
    const float y = bottom - guide * height / range;
    list->AddLine({start.x, y}, {start.x + width, y},
                  ImGui::GetColorU32(ImGuiCol_Separator));
  }
  // The newest sample stays on the right before and after ring wrap.
  for (std::size_t i = history.elapsed.size() - history.count;
       i < history.elapsed.size(); ++i) {
    const float value =
        history.elapsed[(history.next + i) % history.elapsed.size()];
    const float x = start.x + static_cast<float>(i) * step;
    const float y = bottom - std::clamp(value * height / range, 1.f, height);
    list->AddRectFilled(
        {x, y}, {x + std::max(1.f, step - scale), bottom},
        ImGui::GetColorU32(
            color(value > 1000.f / 30 ? theme::warning : theme::accent)));
  }
}

void chart(const DebugView::Readings &info, DebugView::Sample sample,
           float scale) {
  const auto &h = info.history;
  ImGui::SetNextWindowPos(
      {ImGui::GetIO().DisplaySize.x - 442 * scale, 165 * scale});
  ImGui::SetNextWindowSize({420 * scale, 222 * scale});
  if (ImGui::Begin("Frame timing", nullptr, view_flags)) {
    ImGui::TextColored(color(theme::accent), "Frame interval   /   ms  (%zu)",
                       h.count);
    ImGui::SameLine(320 * scale);
    ImGui::TextDisabled("Shift + F9");
    ImGui::Separator();
    const auto [median, p95, peak] = h.summary();
    intervals(h, p95, scale);
    if (h.count)
      ImGui::Text("P50 %.2f    P95 %.2f    Peak %.2f", median, p95, peak);
    else
      ImGui::TextDisabled("Waiting for a second frame");
    if (sample.host_ns) {
      ImGui::Text("Host    %.2f ms",
                  static_cast<double>(sample.host_ns) / 1.e6);
      ImGui::SameLine(210 * scale);
      if (sample.graphics_ns)
        ImGui::Text("GPU     %.2f ms",
                    static_cast<double>(sample.graphics_ns) / 1.e6);
      else
        ImGui::TextDisabled("GPU     --");
    } else {
      ImGui::TextDisabled("Host / GPU sample unavailable");
    }
    ImGui::Separator();
    const auto &engine = info.engine;
    ImGui::Text("Engine   %.*s", static_cast<int>(engine.status.size()),
                engine.status.data());
    ImGui::SameLine(210 * scale);
    ImGui::Text("Delay   %.1f s", engine.delay);
    pressure("Air 1", engine.first_bar);
    ImGui::SameLine(210 * scale);
    pressure("Air 2", engine.second_bar);
  }
  ImGui::End();
}
} // namespace

struct DebugView::Impl {
  ImGuiContext *context{};
  ImGuiStyle base;
  float scale{};
  std::shared_ptr<render::OverlayMesh> mesh;
  std::unordered_map<ImTextureID, std::shared_ptr<const Image>> atlases;
  struct Slot {
    std::unique_ptr<render::RenderTimer> query;
    std::uint64_t start{}, host_ns{};
  };
  std::array<Slot, 6> slots;
  Slot *active{};
  std::uint64_t latest_start{};
  Sample sample{};
  bool supported = true;

  Impl() {
    IMGUI_CHECKVERSION();
    context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    auto &io = ImGui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard |
                      ImGuiConfigFlags_NoMouseCursorChange;
    io.BackendRendererName = "OpenBus";
    io.BackendFlags |= capabilities;
    io.Fonts->AddFontDefaultVector();
    auto &style = base;
    style.FontSizeBase = 16;
    style.WindowPadding = {14, 12};
    style.ItemSpacing = {8, 6};
    style.Colors[ImGuiCol_WindowBg] = color(theme::hud);
    style.Colors[ImGuiCol_Text] = color(theme::text);
    style.Colors[ImGuiCol_TextDisabled] = color(theme::muted);
    style.Colors[ImGuiCol_Border] = style.Colors[ImGuiCol_Separator] =
        color(theme::line);
    style.Colors[ImGuiCol_FrameBg] = color(theme::well);
  }

  ~Impl() {
    ImGui::SetCurrentContext(context);
    for (auto *texture : ImGui::GetPlatformIO().Textures) {
      texture->SetTexID(ImTextureID_Invalid);
      texture->SetStatus(ImTextureStatus_Destroyed);
    }
    auto &io = ImGui::GetIO();
    io.BackendRendererName = nullptr;
    io.BackendFlags &= ~capabilities;
    ImGui::DestroyContext(context);
  }

  void update(ImTextureData &texture) {
    if (texture.Status == ImTextureStatus_WantDestroy) {
      atlases.erase(texture.TexID);
      texture.SetTexID(ImTextureID_Invalid);
      texture.SetStatus(ImTextureStatus_Destroyed);
    } else if (texture.Status == ImTextureStatus_WantCreate ||
               texture.Status == ImTextureStatus_WantUpdates) {
      if (texture.Format != ImTextureFormat_RGBA32)
        throw std::logic_error("Expected an RGBA font atlas");
      // A previous frame may still be inspected. Publish an immutable
      // snapshot only when ImGui requests new glyphs or resizes the atlas.
      const auto id = first_atlas + static_cast<ImTextureID>(texture.UniqueID);
      atlases[id] = std::make_shared<const Image>(
          Image{texture.Width,
                texture.Height,
                {texture.Pixels, texture.Pixels + texture.GetSizeInBytes()}});
      texture.SetTexID(id);
      texture.SetStatus(ImTextureStatus_OK);
    }
  }

  void publish(render::Frame &frame, const ImDrawData &draw) {
    if (draw.Textures)
      for (auto *texture : *draw.Textures)
        update(*texture);
    if (!mesh || mesh.use_count() != 1)
      mesh = std::make_shared<render::OverlayMesh>();
    mesh->vertices.clear();
    mesh->indices.clear();
    mesh->batches.clear();
    mesh->vertices.reserve(static_cast<std::size_t>(draw.TotalVtxCount));
    mesh->indices.reserve(static_cast<std::size_t>(draw.TotalIdxCount));
    const auto x = [&](float v) {
      return (v - draw.DisplayPos.x) * draw.FramebufferScale.x;
    };
    const auto y = [&](float v) {
      return (v - draw.DisplayPos.y) * draw.FramebufferScale.y;
    };
    for (const auto *list : draw.CmdLists) {
      const auto base = static_cast<std::uint32_t>(mesh->vertices.size());
      for (const auto &v : list->VtxBuffer) {
        static_assert(IM_COL32_R_SHIFT == 0 && IM_COL32_A_SHIFT == 24);
        mesh->vertices.push_back(
            {x(v.pos.x), y(v.pos.y), v.uv.x, v.uv.y,
             std::bit_cast<std::array<std::uint8_t, 4>>(v.col)});
      }
      for (const auto &cmd : list->CmdBuffer) {
        if (cmd.UserCallback)
          throw std::logic_error("Unexpected callback in diagnostics");
        const auto clip = cmd.ClipRect;
        const int left = std::max(0, static_cast<int>(x(clip.x)));
        const int top = std::max(0, static_cast<int>(y(clip.y)));
        const int right =
            std::min(frame.width, static_cast<int>(std::ceil(x(clip.z))));
        const int bottom =
            std::min(frame.height, static_cast<int>(std::ceil(y(clip.w))));
        if (!cmd.ElemCount || left >= right || top >= bottom)
          continue;
        auto &batch = mesh->batches.emplace_back();
        batch.first = static_cast<std::uint32_t>(mesh->indices.size());
        batch.count = cmd.ElemCount;
        batch.left = left;
        batch.top = top;
        batch.right = right;
        batch.bottom = bottom;
        const auto id = cmd.GetTexID();
        if (id >= first_atlas)
          batch.atlas = atlases.at(id);
        else
          batch.image =
              frame.mirrors.at(static_cast<std::size_t>(id - 1)).texture;
        for (unsigned i = 0; i < cmd.ElemCount; ++i)
          mesh->indices.push_back(base + cmd.VtxOffset +
                                  list->IdxBuffer.Data[cmd.IdxOffset + i]);
      }
    }
    frame.ui.mesh = mesh;
  }
};

DebugView::DebugView() : data(std::make_unique<Impl>()) {}
DebugView::~DebugView() = default;

void DebugView::draw(render::Frame &frame, const Readings &info) {
  ImGui::SetCurrentContext(data->context);
  auto &io = ImGui::GetIO();
  // Scale the font itself and keep glyph edges aligned to real pixels.
  const float scale = Canvas::factor(frame.width, frame.height);
  if (scale != data->scale) {
    data->scale = scale;
    auto &style = ImGui::GetStyle();
    style = data->base;
    style.ScaleAllSizes(scale);
    style.FontSizeBase = std::max(1.f, std::round(16 * scale));
  }
  io.DisplaySize = {static_cast<float>(frame.width),
                    static_cast<float>(frame.height)};
  const auto &h = info.history;
  io.DeltaTime =
      h.count
          ? std::clamp(
                h.elapsed[(h.next + h.elapsed.size() - 1) % h.elapsed.size()] *
                    .001f,
                .0001f, .5f)
          : 1.f / 60;
  ImGui::NewFrame();
  if (info.stats)
    renderer(frame, info, scale);
  if (h.visible)
    chart(info, latest(), scale);
  ImGui::Render();
  data->publish(frame, *ImGui::GetDrawData());
}

void DebugView::begin(render::Device &device, std::uint64_t start_ns) {
  // Query results arrive asynchronously. If every slot is occupied skip
  // this measurement rather than blocking the driver or mixing frames.
  for (auto &slot : data->slots) {
    if (slot.start && slot.query && slot.query->ready()) {
      const auto elapsed = slot.query->elapsed_ns();
      if (slot.start > data->latest_start) {
        data->sample = {slot.host_ns, elapsed};
        data->latest_start = slot.start;
      }
      slot.start = 0;
    }
    if (!slot.start && !data->active)
      data->active = &slot;
  }
  if (auto *slot = data->active) {
    slot->start = start_ns;
    if (!slot->query && data->supported) {
      slot->query = device.timer();
      data->supported = bool(slot->query);
    }
    if (slot->query)
      slot->query->begin();
  }
}

void DebugView::submitted() {
  if (auto *slot = data->active; slot && slot->query)
    slot->query->end();
}

void DebugView::presented(std::uint64_t now_ns) {
  if (auto *slot = data->active) {
    slot->host_ns = now_ns - slot->start;
    if (!slot->query) {
      data->sample = {slot->host_ns, 0};
      slot->start = 0;
    }
    data->active = nullptr;
  }
}

DebugView::Sample DebugView::latest() const { return data->sample; }
} // namespace openbus::app
