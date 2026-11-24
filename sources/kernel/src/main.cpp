#include <interrupt_controller.h>

#include <drivers/timer.h>
#include <process/process_manager.h>
#include <fs/filesystem.h>

#include <drivers/uart.h>

extern "C" void Timer_Callback() {
    sProcessMgr.Schedule();
}

extern "C" unsigned char __init_task_elf[];
extern "C" unsigned int __init_task_elf_len;

extern "C" unsigned char __ntp_task_elf[];
extern "C" unsigned int __ntp_task_elf_len;

extern "C" int _kernel_main(void) {
    // inicializace souboroveho systemu
    sFilesystem.Initialize();

    // vytvoreni hlavniho systemoveho (idle) procesu
    sProcessMgr.Create_Process(__init_task_elf, __init_task_elf_len, true);

    // jediny uzivatelsky task obstarava NTP klienta a vystup na OLED
    sProcessMgr.Create_Process(__ntp_task_elf, __ntp_task_elf_len, false);

    // zatim zakazeme IRQ casovace
    sInterruptCtl.Disable_Basic_IRQ(hal::IRQ_Basic_Source::Timer);

    // nastavime casovac - v callbacku se provadi planovani procesu
    sTimer.Enable(Timer_Callback, 0x80, NTimer_Prescaler::Prescaler_1);

    // povolime IRQ casovace
    sInterruptCtl.Enable_Basic_IRQ(hal::IRQ_Basic_Source::Timer);

    // povolime IRQ (nebudeme je maskovat) a od tohoto momentu je vse v rukou planovace
    sInterruptCtl.Set_Mask_IRQ(false);

    // vynutime prvni spusteni planovace - rovnou se naplanuje prvni proces
    sProcessMgr.Schedule();

    // tohle uz se nejspis vubec nespusti, CPU byl uz pridelen nejakemu tasku, a od ted uz se o nej budou stridat pouze tasky
    while (true) {
        // hang
    }

    return 0;
}
