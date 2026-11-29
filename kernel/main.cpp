/**
 * @file main.cpp
 *
 * カーネル本体のプログラムを書いたファイル
 */

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdarg>

#include <numeric>
#include <vector>

#include "frame_buffer_config.hpp"
#include "memory_map.hpp"
#include "graphics.hpp"
#include "mouse.hpp"
#include "font.hpp"
#include "console.hpp"
#include "pci.hpp"
#include "logger.hpp"
#include "usb/xhci/xhci.hpp"
#include "interrupt.hpp"
#include "asmfunc.h"
#include "segment.hpp"
#include "paging.hpp"
#include "memory_manager.hpp"
#include "window.hpp"
#include "layer.hpp"
#include "message.hpp"
#include "timer.hpp"
#include "acpi.hpp"

int printk(const char* format, ...) {
    va_list ap;
    int result;
    char s[1024];

    va_start(ap, format);
    result = vsprintf(s, format, ap);
    va_end(ap);

    console->PutString(s);
    return result;
}

std::shared_ptr<Window> main_window;
unsigned int main_window_layer_id;
void InitializeMainWindow() {
    main_window = std::make_shared<Window>(160, 52, screen_config.pixel_format);
    DrawWindow(*main_window->Writer(), "Hello Window");

    main_window_layer_id = layer_manager->NewLayer()
        .SetWindow(main_window)
        .SetDraggable(true)
        .Move({300, 100})
        .ID();

    layer_manager->UpDown(main_window_layer_id, std::numeric_limits<int>::max());
}

std::deque<Message>* main_queue;

/**
 * カーネルで使うスタック領域
 * asmfunc.asmで、UEFIのスタックからRSPレジスタをkernel_main_stackの末尾ににセットしてる
 */
alignas(16) uint8_t kernel_main_stack[1024 * 1024];

// asmfunc.asmから kernel_main_stack をセットした後に呼ばれる
extern "C" void KernelMainNewStack(
        const FrameBufferConfig& frame_buffer_config_ref,
        const MemoryMap& memory_map_ref,
        const acpi::RSDP& acpi_table) {
    MemoryMap memory_map{memory_map_ref};

    InitializeGraphics(frame_buffer_config_ref);
    InitializeConsole();

    printk("Welcome to MikanOS!\n");
    SetLogLevel(kInfo);

//    // memory_mapの確認
//    const std::array available_memory_types{
//        MemoryType::kEfiBootServicesCode,
//        MemoryType::kEfiBootServicesData,
//        MemoryType::kEfiConventionalMemory,
//    };
//    printk("memory_map: %p\n", &memory_map);
//    for (uintptr_t iter = reinterpret_cast<uintptr_t>(memory_map->buffer);
//            iter < reinterpret_cast<uintptr_t>(memory_map->buffer) + memory_map->map_size;
//            iter += memory_map->descriptor_size) {
//        auto desc = reinterpret_cast<MemoryDescriptor*>(iter);
//        for (int i = 0; i < available_memory_types.size(); ++i) {
//            if (desc->type == available_memory_types[i]) {
//                printk("type = %u, phys = %08lx - %08lx, pages = %lu, attr = %08lx\n",
//                        desc->type,
//                        desc->physical_start,
//                        desc->physical_start + desc->number_of_pages * 4096 - 1,
//                        desc->number_of_pages,
//                        desc->attribute);
//            }
//        }

    InitializeSegmentation();
    InitializePaging();
    InitializeMemoryManager(memory_map);
    ::main_queue = new std::deque<Message>(32);
    InitializeInterrupt(main_queue);

    InitializePCI();
    usb::xhci::Initialize();

    __asm__("sti"); // CPUの割り込みを有効化

    InitializeLayer();
    InitializeMainWindow();
    InitializeMouse();
    layer_manager->Draw({{0, 0}, ScreenSize()});

    acpi::Initialize(acpi_table);
    InitializeLAPICTimer(*main_queue);
    timer_manager->AddTimer(Timer(200, 2));
    timer_manager->AddTimer(Timer(600, -1));

    char str[128];

    while (true) {
        __asm__("cli");
        const auto tick = timer_manager->CurrentTick();
        __asm__("sti");

        sprintf(str, "%010lu", tick);
        FillRectangle(*main_window->Writer(), {24, 28}, {8 * 10, 16}, {0xc6, 0xc6, 0xc6});
        WriteString(*main_window->Writer(), {24, 28}, str, {0, 0, 0});
        layer_manager->Draw(main_window_layer_id);

        // CPUの割り込みフラグを0にする命令。0だとCPUは外部割り込みを受け取らなくなる
        __asm__("cli");

        if (main_queue->size() == 0) {
            __asm__("sti\n\thlt");
            continue;
        }

        Message msg = main_queue->front();
        main_queue->pop_front();

        // CPUの割り込みフラグを1にする命令
        __asm__("sti");

        switch (msg.type) {
            case Message::kInterruptXHCI:
                usb::xhci::ProcessEvents();
                break;
            case Message::kTimerTimeout:
                printk("Timer: timeout = %lu, value = %d\n",
                        msg.arg.timer.timeout, msg.arg.timer.value);
                if (msg.arg.timer.value > 0) {
                    timer_manager->AddTimer(
                            Timer(msg.arg.timer.timeout + 100, msg.arg.timer.value + 1));
                }
                break;
            default:
                Log(kError, "Unknown message type: %d\n", msg.type);
        }
    }
}

extern "C" void __cxa_pure_virtual() {
    while (1) __asm__("hlt");
}

