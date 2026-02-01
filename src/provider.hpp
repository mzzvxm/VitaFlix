#pragma once
#include <stddef.h>
#include "tmdb.hpp"

int provider_get_stream_url(TmdbType type, int tmdb_id, char *out, size_t out_sz, char *err, size_t err_sz);
