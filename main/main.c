#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>
#include <math.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "led_strip.h"
#include "cnbc_quote.h"
#include "quote_schedule.h"
#include "pixel.h"
#include "usb_source.h"
#include "wifi_manager.h"

// Test mode uses a random number instead of performing an HTTP request
#define LED_TEST_MODE 0
#define QUOTE_BODY_LIMIT 4096

#define LED_DATA_GPIO 13

#define LED_COUNT 32

#define ANIMATION_UPDATE_RATE_HZ 60
#define ANIMATION_DURATION_SECONDS 3.0
#define DATA_QUERY_TASK_STACK_SIZE 12288
#define DATA_QUERY_TASK_PRIORITY 5
#define WIFI_SETUP_WAVE_PERIOD_US 4000000
#define WIFI_SETUP_WAVE_MIN_INTENSITY 0.15
#define VERSION_DISPLAY_HOLD_MS 1200
#define VERSION_DISPLAY_PAUSE_MS 350

/* app state machine */
typedef enum application_state {
    application_state_start,
    application_state_offline,
    application_state_online,
} application_state;

#define ENUM_TO_STRING_CASE(x) case x: return #x
char *application_state_label_for_value(application_state state);
char *application_state_label_for_value(application_state state) {
    switch (state) {
        ENUM_TO_STRING_CASE(application_state_start);
        ENUM_TO_STRING_CASE(application_state_offline);
        ENUM_TO_STRING_CASE(application_state_online);
    }
    return NULL;
}

/* app state data */
typedef struct application_data {
    application_state state;
    led_strip_handle_t led_strip;
    TaskHandle_t data_query_task;
    pixel_color_t current_pixel_color;
} application_data_t;

static application_data_t application_data;

/* prototypes */
static void data_query_task(void *arg);
static void initialize_led_strip(application_data_t *app_data);
static void update_led_strip(pixel_color_t pixel_color, led_strip_handle_t led_strip);
static void update_led_strip_pixels(const pixel_color_t pixels[LED_COUNT],
                                    led_strip_handle_t led_strip);
static void query_stock_data(application_data_t *app_data, quote_schedule_t *schedule);
static void show_quote(application_data_t *app_data, const cnbc_quote_t *quote);
static void wifi_status_changed(wifi_setup_status_t status);
static void show_usb_power_capability(usb_source_measurement_t measurement,
                                      led_strip_handle_t led_strip);
static void show_firmware_version(led_strip_handle_t led_strip);
static bool fetch_quote(cnbc_quote_t *quote, quote_response_time_t *response_time);

static const char *LOG_TAG = "color-lamp-stand-app";
static uint8_t maximum_led_brightness = 3;
static SemaphoreHandle_t led_mutex;

static void application_transition_to_state(application_data_t *app_data, application_state new_state)
{
    ESP_LOGI(LOG_TAG, "Application state transition from %s to %s",
             application_state_label_for_value(app_data->state), application_state_label_for_value(new_state));
    app_data->state = new_state;
    // Only the latest connectivity change matters if Wi-Fi cycles during a request.
    xTaskNotify(app_data->data_query_task, new_state, eSetValueWithOverwrite);
}


void wifi_event_handler(void *event_handler_arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    ESP_LOGI(LOG_TAG, "Wifi event handler, event id %d, event data %p", event_id, event_data);
    application_data_t *app_data = event_handler_arg;

    if (event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(LOG_TAG, "WIFI_EVENT_STA_START");
    } else if (event_id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(LOG_TAG, "WIFI_EVENT_STA_CONNECTED");
    } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGI(LOG_TAG, "WIFI_EVENT_STA_DISCONNECTED");
        application_transition_to_state(app_data, application_state_offline);
    }    
}

void ip_event_handler(void *event_handler_arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    ESP_LOGI(LOG_TAG, "IP event handler, event id %d, event data %p", event_id, event_data);
    application_data_t *app_data = event_handler_arg;

    if (event_id == IP_EVENT_STA_GOT_IP) {
        ESP_LOGI(LOG_TAG, "IP_EVENT_STA_GOT_IP");

        application_transition_to_state(app_data, application_state_online);
    }

}


void app_main(void)
{
    ESP_LOGI(LOG_TAG, "Starting color lamp stand");

    usb_source_measurement_t usb_source = usb_source_measure();
    maximum_led_brightness = usb_source.maximum_led_brightness;

    initialize_led_strip(&application_data);
    update_led_strip(pixel_color_black, application_data.led_strip);
    show_usb_power_capability(usb_source, application_data.led_strip);
    show_firmware_version(application_data.led_strip);

    BaseType_t task_created = xTaskCreate(data_query_task, "data_query",
                                         DATA_QUERY_TASK_STACK_SIZE, &application_data,
                                         DATA_QUERY_TASK_PRIORITY,
                                         &application_data.data_query_task);
    ESP_ERROR_CHECK(task_created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    ESP_ERROR_CHECK(wifi_manager_initialize_and_connect(wifi_status_changed));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               wifi_event_handler, &application_data));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               ip_event_handler, &application_data));
    wifi_manager_start_reset_button_monitor(wifi_status_changed);

    application_transition_to_state(&application_data, application_state_online);

}

static void wifi_status_changed(wifi_setup_status_t status)
{
    static int64_t portal_started_us = -1;
    if (status != WIFI_SETUP_STATUS_PORTAL) {
        portal_started_us = -1;
    }
    pixel_color_t color = pixel_color_black;
    switch (status) {
        case WIFI_SETUP_STATUS_CONNECTING:
            color = (pixel_color_t){.brightness = 6, .b = 0xff};
            break;
        case WIFI_SETUP_STATUS_PORTAL: {
            int64_t now_us = esp_timer_get_time();
            if (portal_started_us < 0) {
                portal_started_us = now_us;
            }
            double phase = (double)((now_us - portal_started_us) % WIFI_SETUP_WAVE_PERIOD_US)
                           / WIFI_SETUP_WAVE_PERIOD_US;
            // Keep a faint floor so the ring remains visible behind the crest.
            // Scale channels, not the five-bit brightness, to avoid visible steps
            // and a clipped, flat peak on low-power USB sources.
            pixel_color_t pixels[LED_COUNT];
            for (int pixel = 0; pixel < LED_COUNT; ++pixel) {
                // Divide by LED_COUNT, not LED_COUNT - 1, so the wrap from
                // D32 to D1 has the same phase spacing as every other pair.
                double position = (double)pixel / LED_COUNT;
                double intensity = WIFI_SETUP_WAVE_MIN_INTENSITY +
                    (1.0 - WIFI_SETUP_WAVE_MIN_INTENSITY) *
                    (0.5 + 0.5 * cos((position - phase) * 2.0 * M_PI));
                pixels[pixel] = (pixel_color_t){.brightness = 6,
                                                .r = (uint8_t)lround(255 * intensity),
                                                .g = (uint8_t)lround(96 * intensity)};
            }
            update_led_strip_pixels(pixels, application_data.led_strip);
            return;
        }
        case WIFI_SETUP_STATUS_TESTING:
            color = (pixel_color_t){.brightness = 12, .b = 0xff};
            break;
        case WIFI_SETUP_STATUS_TESTING_DIM:
            color = (pixel_color_t){.brightness = 3, .b = 0xff};
            break;
        case WIFI_SETUP_STATUS_FAILED:
            color = (pixel_color_t){.brightness = 8, .r = 0xff};
            break;
        case WIFI_SETUP_STATUS_CONNECTED:
            color = (pixel_color_t){.brightness = 8, .g = 0xff};
            break;
        case WIFI_SETUP_STATUS_RESETTING:
            color = (pixel_color_t){.brightness = 15, .r = 0xff};
            break;
    }
    update_led_strip(color, application_data.led_strip);
}

static void initialize_led_strip(application_data_t *app_data)
{
    led_strip_config_t strip_config = {
        .strip_gpio_num = LED_DATA_GPIO,
        .max_leds = LED_COUNT,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags.invert_out = false,
    };
    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 0,
        .flags.with_dma = true,
    };
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config,
                                             &app_data->led_strip));

    led_mutex = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(led_mutex == NULL ? ESP_ERR_NO_MEM : ESP_OK);
}

static TickType_t wait_until(int64_t deadline_us)
{
    if (deadline_us == INT64_MAX) {
        return portMAX_DELAY;
    }
    int64_t remaining_us = deadline_us - esp_timer_get_time();
    if (remaining_us <= 0) {
        return 0;
    }
    // Long server cooldowns can exceed the range of a FreeRTOS tick count.
    if (remaining_us > QUOTE_INTERVAL_SECONDS * 1000000LL) {
        remaining_us = QUOTE_INTERVAL_SECONDS * 1000000LL;
    }
    return (remaining_us * configTICK_RATE_HZ + 999999) / 1000000;
}

static void data_query_task(void *arg)
{
    application_data_t *app_data = arg;
    quote_schedule_t schedule = {0};
    bool online = false;
    while (true) {
        TickType_t wait = wait_until(quote_schedule_wakeup(&schedule, online));
        uint32_t state;
        if (xTaskNotifyWait(0, UINT32_MAX, &state, wait)) {
            online = state == application_state_online;
            if (online) {
                quote_schedule_reconnect(&schedule, esp_timer_get_time());
            }
        }
        if (online && esp_timer_get_time() >= schedule.next_us) {
            query_stock_data(app_data, &schedule);
            ESP_LOGI(LOG_TAG, "Data query task minimum free stack: %u bytes",
                     (unsigned int)uxTaskGetStackHighWaterMark(NULL));
        }
        if (quote_schedule_expire(&schedule, esp_timer_get_time())) {
            ESP_LOGW(LOG_TAG, "Last quote is %d minutes old", QUOTE_MAX_AGE_SECONDS / 60);
            show_quote(app_data, NULL);
        }
    }
}

static void query_stock_data(application_data_t *app_data, quote_schedule_t *schedule)
{
    ESP_LOGI(LOG_TAG, "Querying data");
    cnbc_quote_t quote;
    quote_response_time_t response_time = {0};
#if LED_TEST_MODE
    quote = (cnbc_quote_t){.session = "test", .change = esp_random() % 2 ? -1.0 : 1.0};
    bool valid = true;
#else
    bool valid = fetch_quote(&quote, &response_time);
#endif
    int64_t now_us = esp_timer_get_time();
    quote_schedule_result(schedule, &response_time, valid, now_us);
#if LED_TEST_MODE
    schedule->next_us = now_us + 5000000;
#endif
    long long delay_seconds = (schedule->next_us - now_us + 999999) / 1000000;
    if (valid) {
        ESP_LOGI(LOG_TAG, "%s session=%s change=%+.4f, next quote in %lld s",
                 STOCK_SYMBOL, quote.session, quote.change, delay_seconds);
        show_quote(app_data, &quote);
    } else {
        ESP_LOGW(LOG_TAG, "No valid quote for %s, retry in %lld s%s", STOCK_SYMBOL,
                 delay_seconds, schedule->not_before_us ? " (Retry-After)" : "");
        if (!schedule->expires_us) {
            show_quote(app_data, NULL);
        }
    }
}

static void show_quote(application_data_t *app_data, const cnbc_quote_t *quote)
{
    pixel_color_t new_color = pixel_color_white;
    const char *color_name = "white";
    if (quote && quote->change < 0) {
        new_color = pixel_color_red;
        color_name = "red";
    } else if (quote && quote->change > 0) {
        new_color = pixel_color_green;
        color_name = "green";
    }

    if (pixel_color_equal(app_data->current_pixel_color, new_color)) {
        ESP_LOGI(LOG_TAG, "LEDs remain %s", color_name);
        return;
    }

    int update_steps = ANIMATION_DURATION_SECONDS * ANIMATION_UPDATE_RATE_HZ;
    double update_increment = 1.0 / update_steps;
    TickType_t update_step_delay_ticks = ((TickType_t)(ANIMATION_DURATION_SECONDS * 1000) / update_steps / portTICK_PERIOD_MS);
    for (double x = 0.0; x <= 1.0; x += update_increment) {
        // pixel_color_t step_color = interpolate_pixel_color(app_data->current_pixel_color, new_color, x);
        pixel_color_t step_color = interpolate_pixel_color3(app_data->current_pixel_color, pixel_color_black, new_color, x);
        update_led_strip(step_color, app_data->led_strip);
        vTaskDelay(update_step_delay_ticks);
    }

    app_data->current_pixel_color = new_color;
    ESP_LOGI(LOG_TAG, "LEDs updated to %s", color_name);
}

static uint8_t apply_brightness(uint8_t channel, uint8_t brightness)
{
    return ((uint16_t)channel * brightness + 15) / 31;
}

static void update_led_strip_pixels(const pixel_color_t pixels[LED_COUNT],
                                    led_strip_handle_t led_strip)
{
    xSemaphoreTake(led_mutex, portMAX_DELAY);

    for (int pixel = 0; pixel < LED_COUNT; ++pixel) {
        uint8_t brightness = pixels[pixel].brightness;
        if (brightness > maximum_led_brightness) {
            brightness = maximum_led_brightness;
        }
        uint8_t red = apply_brightness(pixels[pixel].r, brightness);
        uint8_t green = apply_brightness(pixels[pixel].g, brightness);
        uint8_t blue = apply_brightness(pixels[pixel].b, brightness);
        ESP_ERROR_CHECK(led_strip_set_pixel(led_strip, pixel, red, green, blue));
    }
    ESP_ERROR_CHECK(led_strip_refresh(led_strip));
    xSemaphoreGive(led_mutex);
}

static void update_led_strip(pixel_color_t pixel_color, led_strip_handle_t led_strip)
{
    pixel_color_t pixels[LED_COUNT];
    for (int pixel = 0; pixel < LED_COUNT; ++pixel) {
        pixels[pixel] = pixel_color;
    }
    update_led_strip_pixels(pixels, led_strip);
}

static void show_usb_power_capability(usb_source_measurement_t measurement,
                                      led_strip_handle_t led_strip)
{
    if (!measurement.measurement_valid) {
        pixel_color_t error = {.brightness = 10, .r = 0xff};
        for (int flash = 0; flash < 2; ++flash) {
            update_led_strip(error, led_strip);
            vTaskDelay(pdMS_TO_TICKS(180));
            update_led_strip(pixel_color_black, led_strip);
            vTaskDelay(pdMS_TO_TICKS(180));
        }
    }

    int illuminated_pixels;
    pixel_color_t gauge_color;
    switch (measurement.current) {
        case USB_SOURCE_CURRENT_3_A:
            illuminated_pixels = LED_COUNT;
            gauge_color = (pixel_color_t){.brightness = 10, .g = 0xff};
            break;
        case USB_SOURCE_CURRENT_1_5_A:
            illuminated_pixels = LED_COUNT / 2;
            gauge_color = (pixel_color_t){.brightness = 10, .g = 0x80, .b = 0xff};
            break;
        case USB_SOURCE_CURRENT_DEFAULT:
        default:
            illuminated_pixels = LED_COUNT / 4;
            gauge_color = (pixel_color_t){.brightness = 10, .r = 0xff, .g = 0x60};
            break;
    }

    pixel_color_t pixels[LED_COUNT] = {0};
    TickType_t sweep_delay = pdMS_TO_TICKS(500 / illuminated_pixels);
    for (int pixel = 0; pixel < illuminated_pixels; ++pixel) {
        pixels[pixel] = gauge_color;
        update_led_strip_pixels(pixels, led_strip);
        vTaskDelay(sweep_delay);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    uint8_t starting_brightness = gauge_color.brightness;
    if (starting_brightness > maximum_led_brightness) {
        starting_brightness = maximum_led_brightness;
    }
    for (int brightness = starting_brightness; brightness >= 0; --brightness) {
        for (int pixel = 0; pixel < illuminated_pixels; ++pixel) {
            pixels[pixel].brightness = brightness;
        }
        update_led_strip_pixels(pixels, led_strip);
        vTaskDelay(pdMS_TO_TICKS(70));
    }
}

static void show_firmware_version(led_strip_handle_t led_strip)
{
    const char *version = esp_app_get_description()->version;
    unsigned int parts[3];
    char trailing;
    if (sscanf(version, "%u.%u.%u%c", &parts[0], &parts[1], &parts[2], &trailing) != 3) {
        ESP_LOGW(LOG_TAG, "Skipping LED version display: invalid version '%s'", version);
        return;
    }
    for (int part = 0; part < 3; ++part) {
        if (parts[part] > LED_COUNT) {
            ESP_LOGW(LOG_TAG, "Skipping LED version display: '%s' exceeds %d LEDs",
                     version, LED_COUNT);
            return;
        }
    }

    const pixel_color_t backgrounds[3] = {
        // Dim channels rather than brightness so the contrast survives the USB cap.
        {.brightness = 6, .b = 0x55},
        {.brightness = 6, .r = 0x2b, .b = 0x55},
        {.brightness = 6, .r = 0x55, .g = 0x20},
    };
    const pixel_color_t white = {.brightness = 6, .r = 0xff, .g = 0xff, .b = 0xff};
    pixel_color_t pixels[LED_COUNT];

    ESP_LOGI(LOG_TAG, "Displaying firmware version %s", version);
    vTaskDelay(pdMS_TO_TICKS(VERSION_DISPLAY_PAUSE_MS));
    for (int part = 0; part < 3; ++part) {
        // The colored remainder identifies the part even when its count is zero.
        for (int pixel = 0; pixel < LED_COUNT; ++pixel) {
            pixels[pixel] = (unsigned int)pixel < parts[part] ? white : backgrounds[part];
        }
        update_led_strip_pixels(pixels, led_strip);
        vTaskDelay(pdMS_TO_TICKS(VERSION_DISPLAY_HOLD_MS));
        update_led_strip(pixel_color_black, led_strip);
        vTaskDelay(pdMS_TO_TICKS(VERSION_DISPLAY_PAUSE_MS));
    }
}

typedef struct {
    char body[QUOTE_BODY_LIMIT + 1];
    size_t length;
    bool overflow;
    quote_response_time_t *time;
} quote_response_t;

static esp_err_t collect_quote(esp_http_client_event_t *event)
{
    quote_response_t *response = event->user_data;
    if (event->event_id == HTTP_EVENT_ON_HEADER) {
        quote_time_header(response->time, event->header_key, event->header_value, esp_timer_get_time());
        if (event->header_key && event->header_value && strcasecmp(event->header_key, "Date") == 0) {
            ESP_LOGI(LOG_TAG, "HTTP Date %s", event->header_value);
        }
    } else if (event->event_id == HTTP_EVENT_ON_DATA && event->data_len > 0) {
        size_t length = event->data_len;
        if (length > QUOTE_BODY_LIMIT - response->length) {
            response->overflow = true;
        } else {
            memcpy(response->body + response->length, event->data, length);
            response->length += length;
        }
    }
    return ESP_OK;
}

static bool fetch_quote(cnbc_quote_t *quote, quote_response_time_t *response_time)
{
    // JSON fields can span multiple HTTP callbacks. Keep the bounded body off the task stack.
    quote_response_t *response = calloc(1, sizeof(*response));
    if (!response) {
        ESP_LOGE(LOG_TAG, "Unable to allocate CNBC response buffer");
        return false;
    }

    response->time = response_time;
    char user_agent[64];
    snprintf(user_agent, sizeof(user_agent), "ColorLampStand/%s", esp_app_get_description()->version);
    esp_http_client_config_t config = {
        .url = "https://quote.cnbc.com/quote-html-webservice/restQuote/symbolType/symbol"
               "?symbols=" STOCK_SYMBOL "&requestMethod=quick&noform=1&output=json&exthrs=1",
        .user_agent = user_agent,
        .event_handler = collect_quote,
        .user_data = response,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        ESP_LOGE(LOG_TAG, "Unable to initialize CNBC HTTP client");
        free(response);
        return false;
    }

    bool valid = false;
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    response_time->status = status;
    if (err != ESP_OK) {
        ESP_LOGE(LOG_TAG, "CNBC request failed: %s", esp_err_to_name(err));
    } else if (status != 200 || response->overflow) {
        ESP_LOGE(LOG_TAG, "CNBC HTTP %d%s", status, response->overflow ? " (body too large)" : "");
    } else {
        ESP_LOGI(LOG_TAG, "CNBC HTTP %d, %zu bytes", status, response->length);
        valid = cnbc_parse_quote(response->body, quote);
    }
    esp_http_client_cleanup(client);
    free(response);
    return valid;
}
