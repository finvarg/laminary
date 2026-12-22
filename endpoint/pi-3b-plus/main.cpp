#include <circle/actled.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/logger.h>
#include <circle/memory.h>
#include <circle/multicore.h>
#include <circle/net/netsubsystem.h>
#include <circle/sched/scheduler.h>
#include <circle/serial.h>
#include <circle/timer.h>
#include <circle/usb/usbhcidevice.h>

extern "C" void kernel_main();
extern "C" void network_main();
extern "C" void web_main();

class EndpointCores final : public CMultiCoreSupport
{
public:
    EndpointCores() : CMultiCoreSupport(CMemorySystem::Get()) {}
    void Run(unsigned core) override
    {
        if (core == 1) kernel_main();
        if (core == 2) web_main();
        for (;;) asm volatile("wfe");
    }
};

int main()
{
    CActLED led;
    CDeviceNameService devices;
    CSerialDevice serial;
    CExceptionHandler exception;
    CInterruptSystem interrupts;
    CTimer timer(&interrupts);
    CLogger logger(LogNotice, &timer);
    CUSBHCIDevice usb(&interrupts, &timer);
    CScheduler scheduler;
    const u8 ip[] = {192, 168, 1, 77}, mask[] = {255, 255, 255, 0}, gateway[] = {0, 0, 0, 0};
    CNetSubSystem network(ip, mask, gateway, gateway, "laminary-endpoint");
    EndpointCores cores;
    serial.Initialize(115200);
    logger.Initialize(&serial);
    if (!interrupts.Initialize() || !timer.Initialize() || !usb.Initialize()
        || !network.Initialize(false) || !cores.Initialize())
    {
        logger.Write("endpoint", LogError, "Pi 3B+ Ethernet or multicore initialization failed");
        led.Blink(3);
        return EXIT_HALT;
    }

    network_main();
    return EXIT_HALT;
}
