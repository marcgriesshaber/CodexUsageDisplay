#pragma once
/* Public cJSON ABI, linked against the system library; JSON is not mocked. */
typedef struct cJSON cJSON;
cJSON *cJSON_AddObjectToObject(cJSON*,const char*);
cJSON *cJSON_CreateObject(void), *cJSON_AddArrayToObject(cJSON*,const char*);
void cJSON_Delete(cJSON*),cJSON_AddItemToArray(cJSON*,cJSON*),cJSON_free(void*);
cJSON *cJSON_AddStringToObject(cJSON*,const char*,const char*),*cJSON_AddBoolToObject(cJSON*,const char*,int),*cJSON_AddNumberToObject(cJSON*,const char*,double);
char *cJSON_PrintUnformatted(const cJSON*);
