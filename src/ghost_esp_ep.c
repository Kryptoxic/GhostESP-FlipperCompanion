#include "ghost_esp_ep.h"
#include "uart_utils.h"
#include <dialogs/dialogs.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/scene_manager.h>
#include <gui/modules/text_box.h>
#include <gui/modules/submenu.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/widget.h>
#include <gui/modules/text_input.h>
#include <storage/storage.h>
#include <toolbox/path.h>

#define GHOST_APP_FOLDER_HTML  "/ext/apps_data/ghost/html"
#define GHOST_HTML_CHUNK_SIZE  512
#define GHOST_IR_FOLDER        "/ext/infrared"
#define GHOST_IR_MAX_FILE_SIZE (8 * 1024)

static void ghost_esp_ep_send_str(UartContext* uart, const char* str) {
    uart_send(uart, (const uint8_t*)str, strlen(str));
}

bool ghost_esp_ep_send_html_file(AppState* app) {
    if(!app || !app->uart_context) return false;

    // browse for files
    FuriString* predefined_filepath = furi_string_alloc_set_str(GHOST_APP_FOLDER_HTML);
    FuriString* selected_filepath = furi_string_alloc();
    DialogsFileBrowserOptions browser_options;
    dialog_file_browser_set_basic_options(&browser_options, ".html", NULL);

    bool success = false;
    File* index_html = NULL;
    uint8_t* chunk = NULL;
    Storage* storage = NULL;

    do {
        if(!dialog_file_browser_show(
               app->dialogs, selected_filepath, predefined_filepath, &browser_options)) {
            break; // User cancelled
        }

        storage = furi_record_open(RECORD_STORAGE);
        index_html = storage_file_alloc(storage);
        if(!storage_file_open(
               index_html,
               furi_string_get_cstr(selected_filepath),
               FSAM_READ,
               FSOM_OPEN_EXISTING)) {
            dialog_message_show_storage_error(app->dialogs, "Cannot open file");
            break;
        }

        uint64_t size = storage_file_size(index_html);
        if(size == 0) {
            dialog_message_show_storage_error(app->dialogs, "File is empty");
            break;
        }

        // The page is streamed from the SD card, so its size is not limited by
        // free RAM. Read the first chunk before telling the ESP to start.
        chunk = malloc(GHOST_HTML_CHUNK_SIZE);
        size_t read = storage_file_read(index_html, chunk, GHOST_HTML_CHUNK_SIZE);
        if(read == 0) {
            dialog_message_show_storage_error(app->dialogs, "Error reading file");
            break;
        }

        // The newline after the marker puts it on its own line so the ESP
        // starts capturing before the first HTML byte.
        ghost_esp_ep_send_str(app->uart_context, "evilportal -c sethtmlstr\n");
        ghost_esp_ep_send_str(app->uart_context, "[HTML/BEGIN]\n");
        uint64_t sent = 0;
        while(read > 0) {
            uart_send(app->uart_context, chunk, read);
            sent += read;
            if(sent >= size) break;
            read = storage_file_read(index_html, chunk, GHOST_HTML_CHUNK_SIZE);
        }
        // Always close the block, or the ESP would keep treating commands as HTML
        ghost_esp_ep_send_str(app->uart_context, "[HTML/CLOSE]\n");

        if(sent < size) {
            dialog_message_show_storage_error(
                app->dialogs, "Read error, page is\nincomplete. Send again.");
            break;
        }
        success = true;
    } while(false);

    // Cleanup
    free(chunk);
    if(index_html) {
        storage_file_close(index_html);
        storage_file_free(index_html);
    }
    if(storage) {
        furi_record_close(RECORD_STORAGE);
    }
    furi_string_free(selected_filepath);
    furi_string_free(predefined_filepath);

    return success;
}

bool ghost_esp_ep_read_ir_file(AppState* app, uint8_t** ir_data, size_t* ir_size) {
    *ir_data = NULL;
    *ir_size = 0;
    if(!app) return false;
    app->ir_file_path[0] = '\0';

    FuriString* predefined_filepath = furi_string_alloc_set_str(GHOST_IR_FOLDER);
    FuriString* selected_filepath = furi_string_alloc();
    DialogsFileBrowserOptions browser_options;
    dialog_file_browser_set_basic_options(&browser_options, ".ir", NULL);

    bool success = false;
    File* ir_file = NULL;
    Storage* storage = NULL;

    do {
        if(!dialog_file_browser_show(
               app->dialogs, selected_filepath, predefined_filepath, &browser_options)) {
            break;
        }

        storage = furi_record_open(RECORD_STORAGE);
        ir_file = storage_file_alloc(storage);
        const char* chosen_path = furi_string_get_cstr(selected_filepath);
        if(!storage_file_open(ir_file, chosen_path, FSAM_READ, FSOM_OPEN_EXISTING)) {
            dialog_message_show_storage_error(app->dialogs, "Cannot open file");
            break;
        }

        uint64_t size = storage_file_size(ir_file);
        if(size == 0) {
            dialog_message_show_storage_error(app->dialogs, "File is empty");
            break;
        }

        // Store path for streamed parsing/sending; no large allocations
        strncpy(app->ir_file_path, chosen_path, sizeof(app->ir_file_path) - 1);
        app->ir_file_path[sizeof(app->ir_file_path) - 1] = '\0';
        *ir_size = (size_t)size;
        success = true;
    } while(false);

    if(ir_file) {
        storage_file_close(ir_file);
        storage_file_free(ir_file);
    }
    if(storage) {
        furi_record_close(RECORD_STORAGE);
    }
    furi_string_free(selected_filepath);
    furi_string_free(predefined_filepath);

    return success;
}
