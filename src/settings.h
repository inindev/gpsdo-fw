#ifndef _SETTINGS_H_
#define _SETTINGS_H_

// Settings over the PC Communication Port: $PGDOC,GET, SET and SAVE (see settings.c)

// Sends every setting
void settings_get(void);

// args: "<name>,<value>"; applies one setting and answers with the value in use
void settings_set(char* args);

// Writes the settings to flash, then applies a new PC port baud rate
void settings_save(void);

#endif
