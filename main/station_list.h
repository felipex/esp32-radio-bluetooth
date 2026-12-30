/* The list of stations and which one is chosen, both remembered in NVS. Knows nothing about playing them.
 *
 * Stations are numbered in this order: those of stations.h, the favorites, and the last one chosen by address, if it
 * is not a favorite. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"

#define STATION_URL_BYTES     (256)
#define STATION_NAME_BYTES    (128)
#define MAX_FAVORITES         (10)

/* load the list; NVS must be initialized. Returns false if there is not enough memory. */
bool station_list_init(void);

int station_list_count(void);
int station_list_builtin_count(void);
int station_list_favorite_count(void);

/* changes whenever the numbering does */
uint32_t station_list_version(void);

void station_list_name(int station, char name[STATION_NAME_BYTES]);

/* the chosen station; its number may change while it plays */
int station_list_current(void);
void station_list_current_url(char url[STATION_URL_BYTES]);

/* returns false if there is no such station */
bool station_list_select(int station);

/* choose any http:// address, which becomes the last station unless it is already in the list; returns false if url or
 * name is not acceptable */
bool station_list_select_url(const char *url, const char *name);

/* changes with every choice, but not when the numbering does; and when the last one was made */
uint32_t station_list_choice(void);
TickType_t station_list_choice_time(void);

/* remember the chosen station after a restart, unless another one was chosen after the given choice */
void station_list_save(uint32_t choice);

/* Turn the station chosen by address into a favorite, or remove a favorite. The chosen station remains the same.
 * They fail if the list is not at the given version, since the number could then mean another station. */
bool station_list_favorite_add(int station, uint32_t list_version);
bool station_list_favorite_remove(int station, uint32_t list_version);
