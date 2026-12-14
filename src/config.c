/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stddef.h>
#include <cyaml/cyaml.h>
#include <syslog.h>
#include "config.h"

static const cyaml_schema_field_t gpio_fields_schema[] = {
    CYAML_FIELD_UINT("port", CYAML_FLAG_DEFAULT, sx126x_gpio_t, port),
    CYAML_FIELD_UINT("pin",  CYAML_FLAG_DEFAULT, sx126x_gpio_t, pin),
    CYAML_FIELD_END
};

static const cyaml_schema_field_t config_fields_schema[] = {
    CYAML_FIELD_STRING_PTR("spi",       CYAML_FLAG_POINTER, config_t, radio.spi, 0, CYAML_UNLIMITED),
    CYAML_FIELD_MAPPING("cs",           CYAML_FLAG_DEFAULT, config_t, radio.cs, gpio_fields_schema),
    CYAML_FIELD_MAPPING("rst",          CYAML_FLAG_DEFAULT, config_t, radio.rst, gpio_fields_schema),
    CYAML_FIELD_MAPPING("busy",         CYAML_FLAG_DEFAULT, config_t, radio.busy, gpio_fields_schema),
    CYAML_FIELD_MAPPING("dio1",         CYAML_FLAG_DEFAULT, config_t, radio.dio1, gpio_fields_schema),
    CYAML_FIELD_MAPPING("rx_en",        CYAML_FLAG_DEFAULT, config_t, radio.rx_en, gpio_fields_schema),
    CYAML_FIELD_MAPPING("tx_en",        CYAML_FLAG_DEFAULT, config_t, radio.tx_en, gpio_fields_schema),
    CYAML_FIELD_UINT("tcp_port",        CYAML_FLAG_DEFAULT, config_t, tcp_port),
    CYAML_FIELD_END
};

static const cyaml_schema_value_t config_schema = {
    CYAML_VALUE_MAPPING(CYAML_FLAG_POINTER, config_t, config_fields_schema)
};

static const cyaml_config_t cyaml_config = {
    .log_fn = cyaml_log,
    .mem_fn = cyaml_mem,
    .log_level = CYAML_LOG_WARNING,
};

config_t *config_load(const char *filename) {
    void *config = NULL;
    cyaml_err_t err = cyaml_load_file(filename, &cyaml_config, &config_schema, &config, NULL);

    if (err != CYAML_OK) {
        syslog(LOG_ERR, "%s", cyaml_strerror(err));
        return NULL;
    }

    return config;
}

void config_free(config_t *config) {
    cyaml_free(&cyaml_config, &config_schema, config, 0);
}
