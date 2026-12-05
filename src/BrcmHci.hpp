#pragma once
/*
 * BrcmHci - firmware upload logic for Broadcom BCM20702 over USB HCI.
 * Plain C++ (no IOKit), so it can be tested outside the kernel.
 *
 * Upload sequence (Linux btbcm / BrcmPatchRAM):
 *   HCI_Reset -> Download_Minidriver (0xFC2E) -> 50 ms
 *   -> Write_RAM (0xFC4C) x N -> Launch_RAM (0xFC4E) -> 250 ms
 *   -> HCI_Reset -> Read_Verbose_Config (0xFC79) to confirm the chip answers.
 *
 * "Smart" part: the first HCI_Reset is retried several times with a delay,
 * because on a cold boot the controller may not be ready yet when USB
 * enumerates it. Any failure is reported to the caller, which can reset the
 * USB port and try the whole upload again.
 */

#ifdef KERNEL
#include <sys/types.h>
#else
#include <stdint.h>
#include <stddef.h>
#endif

namespace BrcmHci {

enum Result {
    kOk = 0,
    kErrSend,        /* control transfer failed */
    kErrNoEvent,     /* no Command Complete in time */
    kErrStatus,      /* Command Complete with non-zero status */
};

/* Transport implemented by the kext (or by the test harness). */
class Transport {
public:
    /* Send one HCI command packet (opcode LE, plen, params) on the control pipe. */
    virtual bool sendCommand(const uint8_t *packet, uint32_t length) = 0;
    /* Read one interrupt-pipe transfer into buf. Returns bytes read, 0 on timeout/error. */
    virtual uint32_t readInterrupt(uint8_t *buf, uint32_t capacity, uint32_t timeoutMs) = 0;
    virtual void sleepMs(uint32_t ms) = 0;
    virtual void log(const char *msg, uint32_t a, uint32_t b) = 0;
protected:
    ~Transport() {}   /* non-virtual on purpose: no operator delete needed in the kernel */
};

class Uploader {
public:
    explicit Uploader(Transport &t) : fT(t), fBuild(0) {}

    uint16_t lastBuild() const { return fBuild; }

    /* Send a command and wait for its Command Complete / Command Status. */
    Result command(uint16_t opcode, const uint8_t *params, uint8_t plen, uint32_t timeoutMs,
                   const uint8_t **ret = 0, uint8_t *retLen = 0) {
        uint8_t pkt[3 + 255];
        pkt[0] = (uint8_t)opcode;
        pkt[1] = (uint8_t)(opcode >> 8);
        pkt[2] = plen;
        for (uint32_t i = 0; i < plen; i++) pkt[3 + i] = params[i];
        if (!fT.sendCommand(pkt, 3u + plen)) return kErrSend;

        for (int events = 0; events < 16; events++) {
            uint32_t have = 0, need = 2;
            while (have < need) {
                uint32_t n = fT.readInterrupt(&fEvt[have], (uint32_t)sizeof(fEvt) - have, timeoutMs);
                if (n == 0) return kErrNoEvent;
                have += n;
                if (have >= 2) need = 2u + fEvt[1];
                if (need > sizeof(fEvt)) return kErrNoEvent;
            }
            /* Command Complete: 0E len ncmd opLo opHi status ... */
            if (fEvt[0] == 0x0E && fEvt[1] >= 4 &&
                fEvt[3] == (uint8_t)opcode && fEvt[4] == (uint8_t)(opcode >> 8)) {
                if (ret) *ret = &fEvt[5];
                if (retLen) *retLen = (uint8_t)(fEvt[1] - 3);
                return fEvt[5] == 0 ? kOk : kErrStatus;
            }
            /* Command Status: 0F len status ncmd opLo opHi */
            if (fEvt[0] == 0x0F && fEvt[1] >= 4 &&
                fEvt[4] == (uint8_t)opcode && fEvt[5] == (uint8_t)(opcode >> 8)) {
                return fEvt[2] == 0 ? kOk : kErrStatus;
            }
            /* unrelated event: keep reading */
        }
        return kErrNoEvent;
    }

    /* HCI_Reset, retried while the controller wakes up. */
    Result resetWithRetry(uint32_t tries, uint32_t delayMs) {
        Result r = kErrNoEvent;
        for (uint32_t i = 0; i < tries; i++) {
            r = command(0x0C03, 0, 0, 1000);
            if (r == kOk) {
                if (i) fT.log("HCI_Reset answered after retries", i, 0);
                return kOk;
            }
            fT.sleepMs(delayMs);
        }
        fT.log("HCI_Reset no answer", tries, (uint32_t)r);
        return r;
    }

    Result readBuild() {
        const uint8_t *p = 0; uint8_t l = 0;
        Result r = command(0xFC79, 0, 0, 1000, &p, &l);
        if (r == kOk && l >= 7) fBuild = (uint16_t)(p[5] | (p[6] << 8));
        return r;
    }

    /* Full upload of a blob made of HCI commands (opcode LE, plen, params). */
    Result upload(const uint8_t *fw, size_t size) {
        Result r = resetWithRetry(10, 300);
        if (r != kOk) return r;

        if (readBuild() == kOk) fT.log("build before upload", fBuild, 0);

        r = command(0xFC2E, 0, 0, 1000);                 /* Download_Minidriver */
        if (r != kOk) { fT.log("minidriver failed", (uint32_t)r, 0); return r; }
        fT.sleepMs(50);

        size_t off = 0; uint32_t records = 0;
        while (off + 3 <= size) {
            uint16_t op = (uint16_t)(fw[off] | (fw[off + 1] << 8));
            uint8_t pl = fw[off + 2];
            if (off + 3 + pl > size) break;
            r = command(op, &fw[off + 3], pl, 1000);
            if (op == 0xFC4E) break;                     /* Launch_RAM: reply optional */
            if (r != kOk) { fT.log("Write_RAM failed at record", records, (uint32_t)r); return r; }
            off += 3u + pl;
            records++;
        }
        fT.log("records written", records, 0);
        fT.sleepMs(250);

        r = resetWithRetry(5, 200);
        if (r != kOk) return r;

        r = readBuild();
        if (r != kOk) { fT.log("no answer after launch", (uint32_t)r, 0); return r; }
        fT.log("build after upload", fBuild, 0);
        return kOk;
    }

private:
    Transport &fT;
    uint16_t fBuild;
    uint8_t fEvt[260];
};

} // namespace BrcmHci
