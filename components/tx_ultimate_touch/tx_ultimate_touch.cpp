#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "tx_ultimate_touch.h"

namespace esphome
{
    namespace tx_ultimate_touch
    {
        static const char *TAG = "tx_ultimate_touch";

        static const uint8_t HEADER_BYTE_1 = 0xAA;
        static const uint8_t HEADER_BYTE_2 = 0x55;
        static const uint8_t FRAME_MIN_SIZE = 6;
        static const uint32_t FRAME_IDLE_TIMEOUT_MS = 20;
        static const uint32_t FRAME_GAP_TIMEOUT_MS = 250;

        void TxUltimateTouch::setup()
        {
            ESP_LOGI("log", "%s", "Tx Ultimate Touch is initialized");
        }

        void TxUltimateTouch::loop()
        {
            uint8_t byte;
            while (this->available() && this->read_byte(&byte))
            {
                const uint32_t now = millis();
                const bool contiguous = (now - this->last_byte_ms_) < FRAME_GAP_TIMEOUT_MS;

                if (!contiguous && this->frame_size_ > 0)
                {
                    this->finish_frame_();
                }

                const bool header = contiguous && this->previous_byte_ == HEADER_BYTE_1 && byte == HEADER_BYTE_2;
                this->previous_byte_ = byte;
                this->last_byte_ms_ = now;

                if (header)
                {
                    if (this->frame_size_ > 0)
                    {
                        this->frame_size_--;
                        this->finish_frame_();
                    }
                    this->frame_[0] = HEADER_BYTE_1;
                    this->frame_[1] = HEADER_BYTE_2;
                    this->frame_size_ = 2;
                    continue;
                }

                if (this->frame_size_ >= FRAME_DECODE_SIZE)
                {
                    this->finish_frame_();
                }

                if (this->frame_size_ == 0)
                {
                    continue;
                }

                this->frame_[this->frame_size_++] = byte;

                if (this->frame_size_ >= FRAME_DECODE_SIZE && byte != HEADER_BYTE_1)
                {
                    this->finish_frame_();
                }
            }

            if (this->frame_size_ > 0 && (millis() - this->last_byte_ms_) >= FRAME_IDLE_TIMEOUT_MS)
            {
                this->finish_frame_();
            }
        }

        void TxUltimateTouch::finish_frame_()
        {
            if (this->frame_size_ >= FRAME_MIN_SIZE)
            {
                int bytes[FRAME_HANDLE_SIZE] = {};
                for (uint8_t i = 0; i < this->frame_size_; i++)
                {
                    bytes[i] = this->frame_[i];
                }
                this->handle_touch(bytes);
            }
            else
            {
                ESP_LOGV(TAG, "Discarded incomplete frame (%u bytes)", (unsigned) this->frame_size_);
            }
            this->frame_size_ = 0;
        }

        void TxUltimateTouch::handle_touch(int bytes[])
        {
            ESP_LOGV("UART-Log", "------------");
            for (int i = 0; i < 15; i++)
            {
                ESP_LOGV("UART-Log", "%i", bytes[i]);
            }

            if (is_valid_data(bytes))
            {
                send_touch_(get_touch_point(bytes));
            }
        }

        void TxUltimateTouch::dump_config()
        {
            ESP_LOGCONFIG(TAG, "Tx Ultimate Touch");
        }

        void TxUltimateTouch::send_touch_(TouchPoint tp)
        {
            switch (tp.state)
            {
            case TOUCH_STATE_RELEASE:
                if (tp.x >= 17)
                {
                    tp.x = tp.x - 16;
                    ESP_LOGD(TAG, "Long Press Release (x=%d)", tp.x);
                    this->long_touch_release_trigger_.trigger(tp);
                }
                else
                {
                    ESP_LOGD(TAG, "Release (x=%d)", tp.x);
                    this->release_trigger_.trigger(tp);
                }
                break;

            case TOUCH_STATE_PRESS:
                ESP_LOGD(TAG, "Press (x=%d)", tp.x);
                this->touch_trigger_.trigger(tp);
                break;

            case TOUCH_STATE_SWIPE_LEFT:
                ESP_LOGD(TAG, "Swipe Left (x=%d)", tp.x);
                this->swipe_trigger_left_.trigger(tp);
                break;

            case TOUCH_STATE_SWIPE_RIGHT:
                ESP_LOGD(TAG, "Swipe Right (x=%d)", tp.x);
                this->swipe_trigger_right_.trigger(tp);
                break;

            case TOUCH_STATE_ALL_FIELDS:
                ESP_LOGD(TAG, "Full Touch Release");
                this->full_touch_release_trigger_.trigger(tp);
                break;

            default:
                break;
            }
        }

        bool TxUltimateTouch::is_valid_data(int bytes[])
        {
            bool valid = true;

            if (!(bytes[0] == 170 && bytes[1] == 85 && bytes[2] == 1 && bytes[3] == 2))
            {
                return false;
            }

            int state = get_touch_state(bytes);
            if (state != TOUCH_STATE_PRESS &&
                state != TOUCH_STATE_RELEASE &&
                state != TOUCH_STATE_SWIPE_LEFT &&
                state != TOUCH_STATE_SWIPE_RIGHT &&
                state != TOUCH_STATE_ALL_FIELDS)
            {
                return false;
            }

            if (bytes[6] < 0 && state != TOUCH_STATE_ALL_FIELDS)
            {
                return false;
            }

            return true;
        }

        int TxUltimateTouch::get_x_touch_position(int bytes[])
        {
            int state = bytes[4];
            switch (state)
            {
            case TOUCH_STATE_RELEASE:
                return bytes[5];
                break;

            case TOUCH_STATE_ALL_FIELDS:
                return bytes[5];
                break;

            case TOUCH_STATE_SWIPE_LEFT:
                return bytes[5];
                break;

            case TOUCH_STATE_SWIPE_RIGHT:
                return bytes[5];
                break;

            default:
                return bytes[6];
                break;
            }
        }

        int TxUltimateTouch::get_touch_state(int bytes[])
        {
            int state = bytes[4];

            if (state == TOUCH_STATE_PRESS && bytes[5] != 0)
            {
                state = TOUCH_STATE_RELEASE;
            }

            if (state == TOUCH_STATE_RELEASE && bytes[5] == TOUCH_STATE_ALL_FIELDS)
            {
                state = TOUCH_STATE_ALL_FIELDS;
            }

            if (state == TOUCH_STATE_SWIPE)
            {
                if (bytes[5] == TOUCH_STATE_SWIPE_RIGHT)
                {
                    state = TOUCH_STATE_SWIPE_RIGHT;
                }
                else if (bytes[5] == TOUCH_STATE_SWIPE_LEFT)
                {
                    state = TOUCH_STATE_SWIPE_LEFT;
                }
            }

            return state;
        }

        TouchPoint TxUltimateTouch::get_touch_point(int bytes[])
        {
            TouchPoint tp;

            tp.x = get_x_touch_position(bytes);
            tp.state = get_touch_state(bytes);

            return tp;
        }

    } // namespace tx_ultimate_touch
} // namespace esphome
