// Where a film stands between two of its pictures (0x1294b0): time, and the time of each
float between(vec4 film) { return film.z > film.y ? clamp((film.x - film.y) / (film.z - film.y), 0.0, 1.0) : 0.0; }
