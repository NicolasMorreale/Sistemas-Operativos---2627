/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 07/12/2026
*/

// PROGRAMA FILTER_COPY ---> ./filter_copy [-c | -u | -w] ORIGEN DESTINO
// Donde si no se indica nada, se hace copia por bloques de ORIGEN a DESTINO pero si se indica alguna opcion:
// -c: cat y añade extension .cat
// -u: sort y añade extension .srt
// -w: wc y añade extension .wc
// COMPILACION : g++ -std=c++23 -Wall -Wextra main_filter.cc filter_copy.cc -o filter_copy

#ifndef FILTER_COPY_H
#define FILTER_COPY_H

#include <expected>
#include <system_error>
#include <string>
#include <sys/types.h>
#include <optional>
#include <string_view>

// 0. Estructuras del programa.

enum class FilterType {
    NONE,
    CAT,
    SORT,
    WC
};

struct Options {
    FilterType filter = FilterType::NONE;
    std::string src_path;
    std::string dest_path;
};

enum class ParseArgsErrors {
    unknown_option,
    multiple_filter_options,
    too_many_arguments,
    missing_arguments
};

// 1. Manejo de errores y bloqueo de señales.

std::unexpected<std::system_error> system_error_from_errno(std::string context);
std::expected<void, std::system_error> block_sigpipe();

// 2. Procesamiento de argumentos de la linea de comandos.

void format_usage(const std::string& prog_name);
std::expected<Options, ParseArgsErrors> parse_arguments(int argc, char* argv[]);

// 3. Consultas al sistema de archivos.

bool is_regular_file(const std::string& path);
bool is_directory(const std::string& path);
bool is_same_file(const std::string& src_path, const std::string& dest_path);

// 4. Manipulacion de variable de entorno.

std::optional<std::string> get_variable_ent(const std::string& name);

// 5. Comandos y extensiones.

std::optional<std::string> find_command(std::string_view command);
std::string get_filter_command(FilterType filter);
std::string get_filter_extension(FilterType filter);

// 6. Funcion de copia.

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, mode_t dest_perms = 0644);

// 7. Funcion de copia filtrada.

std::expected<void, std::system_error> copy_file_filtered(const std::string& src_path, const std::string& dest_path, 
const std::string& command_path, mode_t dest_perms = 0644);

#endif