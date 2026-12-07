Minimal stand-ins for the ESP8266_RTOS_SDK headers the firmware sources include, so those
sources compile unchanged with the host compiler. Only what the tested files use is declared;
the behaviour behind them lives in ../mocks/.
