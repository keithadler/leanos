#pragma once
#define URL 768
#define CAP (384 * 1024)
struct response {
    char url[URL], type[80];
    int status, len;
    unsigned char bytes[CAP + 1];
};
int resolve(const char *base, const char *ref, char out[URL]);
const char *fetch(struct response *res, const char *address, int image);
