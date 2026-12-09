/*
 * nfc_reader.h — PN532 NFC/RFID reader over I2C & FreeRTOS task
 */
#ifndef NFC_READER_H
#define NFC_READER_H

/**
 * Task entry point.  Polls the PN532 for ISO14443A cards
 * every ~200 ms.  On detection, pushes a credential_data_t
 * into credential_queue.
 */
void nfc_task(void *arg);

#endif /* NFC_READER_H */
