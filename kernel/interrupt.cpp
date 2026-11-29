/**
 * @file interrupt.cpp
 *
 * 割り込み用のプログラムを集めたファイル
 */

#include "interrupt.hpp"

#include "asmfunc.h"
#include "segment.hpp"
#include "timer.hpp"

std::array<InterruptDescriptor, 256> idt;

void SetIDTEntry(InterruptDescriptor& desc,
        InterruptDescriptorAttribute attr,
        uint64_t offset,
        uint16_t segment_selector) {
    desc.attr = attr;
    desc.offset_low = offset & 0xffffu;
    desc.offset_middle = (offset >> 16) & 0xffffu;
    desc.offset_high = offset >> 32;
    desc.segment_selector = segment_selector;
}

void NotifyEndOfInterrupt() {
    // 0xfee00000 ~ 0xfee00400 はレジスタが置かれている
    volatile auto end_of_interrupt = reinterpret_cast<uint32_t*>(0xfee000b0);
    // レジスタへの書き込みをCPU側のトリガーにしている
    *end_of_interrupt = 0;
}

namespace {
    std::deque<Message>* msg_queue;

    __attribute__((interrupt))
    void IntHandlerXHCI(InterruptFrame* frame) {
        msg_queue->push_back(Message{Message::kInterruptXHCI});
        NotifyEndOfInterrupt();
    }

    __attribute__((interrupt))
    void IntHandlerLAPICTimer(InterruptFrame* frame) {
        LAPICTimerOnInterrupt();
        NotifyEndOfInterrupt();
    }
}

void InitializeInterrupt(std::deque<Message>* msg_queue) {
    ::msg_queue = msg_queue;

    // 割り込みハンドラを登録 (InterruptVector::kXHCIに対する)
    SetIDTEntry(idt[InterruptVector::kXHCI],
            MakeIDTAttr(DescriptorType::kInterruptGate, 0),
            reinterpret_cast<uint64_t>(IntHandlerXHCI),
            kKernelCS);
    // 割り込みハンドラを登録 (InterruptVector::kLAPICTimerに対する)
    SetIDTEntry(idt[InterruptVector::kLAPICTimer],
            MakeIDTAttr(DescriptorType::kInterruptGate, 0),
            reinterpret_cast<uint64_t>(IntHandlerLAPICTimer),
            kKernelCS);
    // 割り込み記述子をCPUに登録
    LoadIDT(sizeof(idt) - 1, reinterpret_cast<uintptr_t>(&idt[0]));
}

