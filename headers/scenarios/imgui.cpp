// The same as imgui.steps, by hand: four frames without a window, in which the mouse presses a button, and what is to be drawn then.
#include <cstdio>
#include <cstring>
#include <imgui.h>

static void print(long long n) { std::printf("%lld\n", n); }
static void bits(float f) {
    unsigned n;
    std::memcpy(&n, &f, sizeof n);
    std::printf("%016llx\n", static_cast<unsigned long long>(n));
}
static void wider(ImGuiSizeCallbackData* data) {
    bits(data->CurrentSize.x);
    print(*static_cast<int*>(data->UserData));
    data->DesiredSize.x = 420;
}
static float height(void* data, int i) {
    print(i);
    return static_cast<float*>(data)[1];
}

int main() {
    print(IMGUI_CHECKVERSION());
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize.x = 640;
    io.DisplaySize.y = 480;
    io.DeltaTime = 0.25f;
    unsigned char* pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    print(w);
    print(h);

    bool down[4] = {false, false, true, false}, on = true;
    float speed = 1.5f, heights[2] = {0, 0.5f};
    char name[16] = "bolt";
    int given = 7;
    ImVec2 middle;
    for (bool pressed : down) {
        io.AddMousePosEvent(middle.x, middle.y);
        io.AddMouseButtonEvent(0, pressed);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(10, 20));
        ImGui::SetNextWindowSizeConstraints(ImVec2(100, 100), ImVec2(600, 400), wider, &given);
        print(ImGui::Begin("Stock"));
        ImGui::Text("%d bolts of %.2f kg, %s", 42, 2.5, "steel");
        print(ImGui::Button("Order"));
        const ImVec2 from = ImGui::GetItemRectMin(), size = ImGui::GetItemRectSize();
        bits(from.x);
        bits(from.y);
        bits(size.x);
        bits(size.y);
        middle = from; // its corner is on it, too
        print(ImGui::Checkbox("in stock", &on));
        print(ImGui::SliderFloat("speed", &speed, 0, 3));
        print(ImGui::InputText("name", name, sizeof name));
        ImGui::PlotLines("load", height, heights, 2, 0, nullptr, 0, 1);
        ImDrawList* const list = ImGui::GetWindowDrawList();
        bits(list->_VtxWritePtr[-18].pos.y); // of the plotted line: behind it are only the four letters
        list->AddRect(from, size, 0xff0000ff);
        ImGui::End();
        ImGui::Render();
    }
    const ImDrawData* const drawn = ImGui::GetDrawData();
    print(drawn->Valid);
    print(drawn->CmdLists.Size);
    print(drawn->TotalVtxCount);
    print(drawn->TotalIdxCount);
    const ImDrawList* const first = drawn->CmdLists[0];
    print(first->CmdBuffer.Size);
    print(first->CmdBuffer[0].ElemCount);
    bits(first->VtxBuffer[0].pos.x);
    bits(first->VtxBuffer[0].pos.y);
    print(first->VtxBuffer[0].col);

    ImVector<int> numbers;
    for (int i = 0; i < 20; ++i) numbers.push_back(i);
    numbers.insert(numbers.begin(), 5);
    print(numbers.Size);
    print(numbers.Capacity);
    print(numbers.find_index(19));
    print(numbers.back());
    ImGuiTextBuffer said;
    said.appendf("%d bolts of %.2f kg, %s", 42, 2.5, "steel");
    said.appendf(" at %g", speed);
    std::printf("%s\n", said.c_str());
    ImGui::DestroyContext();
    print(ImGui::GetCurrentContext() == nullptr);
}
