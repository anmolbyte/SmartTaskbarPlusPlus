#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    JSON_NULL = 0,
    JSON_BOOL,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT
} JsonType;

typedef struct JsonValue JsonValue;

typedef struct {
    char *key;
    JsonValue *value;
} JsonMember;

struct JsonValue {
    JsonType type;
    union {
        bool bool_val;
        double num_val;
        char *str_val;
        struct {
            JsonValue **items;
            size_t count;
            size_t cap;
        } arr;
        struct {
            JsonMember *members;
            size_t count;
            size_t cap;
        } obj;
    } u;
};

JsonValue *json_new_null(void);
JsonValue *json_new_bool(bool b);
JsonValue *json_new_number(double num);
JsonValue *json_new_string(const char *s);
JsonValue *json_new_array(void);
JsonValue *json_new_object(void);
void json_free(JsonValue *v);

JsonValue *json_parse(const char *text);
char *json_serialize(const JsonValue *v, bool pretty);

JsonValue *json_object_get(const JsonValue *obj, const char *key);
bool json_object_set(JsonValue *obj, const char *key, JsonValue *val);
bool json_array_append(JsonValue *arr, JsonValue *val);

bool json_get_bool_member(const JsonValue *obj, const char *key, bool def_val);
double json_get_number_member(const JsonValue *obj, const char *key, double def_val);
const char *json_get_string_member(const JsonValue *obj, const char *key, const char *def_val);
