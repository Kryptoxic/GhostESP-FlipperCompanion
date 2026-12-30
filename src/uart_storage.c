#include "uart_utils.h"
#include "log_manager.h"
#include <furi.h>
#include <stdlib.h>
#include <string.h>
#include <storage/storage.h>
#include "sequential_file.h"
#include "app_log.h"

#define COMMAND_BUFFER_SIZE   128
#define PCAP_WRITE_CHUNK_SIZE 1024u

// Define directories in an array for loop-based creation
static const char* GHOST_DIRECTORIES[] = {
    GHOST_ESP_APP_FOLDER,
    GHOST_ESP_APP_FOLDER_PCAPS,
    GHOST_ESP_APP_FOLDER_LOGS,
    GHOST_ESP_APP_FOLDER_WARDRIVE};

// Helper macro for error handling and cleanup
#define CLEANUP_AND_RETURN(ctx, msg, retval) \
    do {                                     \
        FURI_LOG_E("Storage", msg);          \
        if(ctx) {                            \
            uart_storage_free(ctx);          \
        }                                    \
        return retval;                       \
    } while(0)

void uart_storage_safe_cleanup(UartStorageContext* ctx) {
    if(!ctx) return;

    // Safely close current file if open
    if(ctx->current_file) {
        if(storage_file_is_open(ctx->current_file)) {
            storage_file_sync(ctx->current_file);
            storage_file_close(ctx->current_file);
        }
        ctx->HasOpenedFile = false;
    }

    // Safely close log file if open
    if(ctx->log_file) {
        if(storage_file_is_open(ctx->log_file)) {
            storage_file_sync(ctx->log_file);
            storage_file_close(ctx->log_file);
        }
    }
}

UartStorageContext* uart_storage_init(UartContext* parentContext) {
    UartStorageContext* ctx = malloc(sizeof(UartStorageContext));
    if(!ctx) {
        FURI_LOG_E("Storage", "Failed to allocate UartStorageContext");
        return NULL;
    }
    memset(ctx, 0, sizeof(UartStorageContext));
    ctx->parentContext = parentContext;

    ctx->storage_api = furi_record_open(RECORD_STORAGE);
    if(!ctx->storage_api) {
        FURI_LOG_E("Storage", "Failed to open RECORD_STORAGE");
        free(ctx);
        return NULL;
    }

    ctx->current_file = storage_file_alloc(ctx->storage_api);
    ctx->log_file = storage_file_alloc(ctx->storage_api);
    if(!ctx->current_file || !ctx->log_file) {
        FURI_LOG_E("Storage", "Failed to allocate file handles");
        uart_storage_free(ctx);
        return NULL;
    }

    // Create the directories, retrying once if any is missing afterwards
    for(uint8_t attempt = 0; attempt < 2; attempt++) {
        bool dirs_ok = true;
        for(size_t i = 0; i < COUNT_OF(GHOST_DIRECTORIES); i++) {
            storage_simply_mkdir(ctx->storage_api, GHOST_DIRECTORIES[i]);
            if(!storage_dir_exists(ctx->storage_api, GHOST_DIRECTORIES[i])) {
                FURI_LOG_E("Storage", "Directory not accessible: %s", GHOST_DIRECTORIES[i]);
                dirs_ok = false;
            }
        }
        if(dirs_ok) break;
    }

    // Open the log file, retrying once; the app still works without it
    for(uint8_t attempt = 0; attempt < 2 && !ctx->HasOpenedFile; attempt++) {
        if(attempt) uart_storage_safe_cleanup(ctx);
        ctx->HasOpenedFile = sequential_file_open(
            ctx->storage_api, ctx->log_file, GHOST_ESP_APP_FOLDER_LOGS, "ghost_logs", "txt");
    }
    if(!ctx->HasOpenedFile) {
        FURI_LOG_W("Storage", "Failed to open log file, continuing without logging");
    }

    return ctx;
}

void uart_storage_rx_callback(uint8_t* buf, size_t len, void* context) {
    UartContext* app = (UartContext*)context;

    // Basic sanity checks with detailed logging
    if(!app || !app->storageContext || !buf || len == 0) {
        FURI_LOG_E("Storage", "Invalid parameters in storage callback");
        return;
    }

    // **Ensure PCAP File is Open**
    if(!app->storageContext->current_file ||
       !storage_file_is_open(app->storageContext->current_file)) {
        FURI_LOG_E("Storage", "PCAP file is not open. Data cannot be written.");
        return;
    }

    // Write data and verify with detailed logging
    size_t written = storage_file_write(app->storageContext->current_file, buf, len);
    if(written != len) {
        FURI_LOG_E(
            "Storage", "Failed to write PCAP data: Expected %zu, Written %zu", len, written);
        return;
    }

    FURI_LOG_D("Storage", "Successfully wrote %zu bytes to PCAP file", written);

    // Periodic sync every ~8KB to balance between safety and performance
    static size_t bytes_since_sync = 0;

    // Reset counter if this is the first write to a new file session
    if(bytes_since_sync > 8192 && app->storageContext->HasOpenedFile) {
        bytes_since_sync = 0;
    }

    bytes_since_sync += len;
    FURI_LOG_D("Storage", "Accumulated %zu bytes since last sync", bytes_since_sync);
    if(bytes_since_sync >= 8192) {
        storage_file_sync(app->storageContext->current_file);
        FURI_LOG_D("Storage", "PCAP file synced to storage");
        bytes_since_sync = 0;
    }
}

void uart_storage_reset_logs(UartStorageContext* ctx) {
    if(!ctx || !ctx->storage_api) return;

    if(ctx->log_file) {
        storage_file_close(ctx->log_file);
        storage_file_free(ctx->log_file);
        ctx->log_file = storage_file_alloc(ctx->storage_api);
    }

    ctx->HasOpenedFile = sequential_file_open(
        ctx->storage_api, ctx->log_file, GHOST_ESP_APP_FOLDER_LOGS, "ghost_logs", "txt");

    if(!ctx->HasOpenedFile) {
        FURI_LOG_E("Storage", "Failed to reset log file");
    }
}

void uart_storage_free(UartStorageContext* ctx) {
    if(!ctx) return;

    // Do safe cleanup first
    FURI_LOG_I("Storage", "Safe cleanup: closing open files");
    uart_storage_safe_cleanup(ctx);

    // Free file handles
    FURI_LOG_I("Storage", "Freeing file handles");
    if(ctx->current_file) {
        storage_file_free(ctx->current_file);
        ctx->current_file = NULL;
    }

    if(ctx->log_file) {
        storage_file_free(ctx->log_file);
        ctx->log_file = NULL;
    }

    // Close storage record at the very end
    if(ctx->storage_api) {
        FURI_LOG_I("Storage", "Closing RECORD_STORAGE");
        furi_record_close(RECORD_STORAGE);
        ctx->storage_api = NULL;
    }

    FURI_LOG_I("Storage", "Freeing storage context memory");
    free(ctx);
    FURI_LOG_I("Storage", "Storage context freed");
}
