#include <curl/curl.h>

#include "app.hpp"

int main(int, char **) {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 1;
    int result;
    {
        ntv::App app;
        result = app.run();
    }
    curl_global_cleanup();
    return result;
}
