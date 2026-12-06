/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 29/11/2026
**/

#ifndef COPY_U3_H
#define COPY_U3_H

// -----------------------------------------------
// 1. Estructuras y enumeraciones de configuracion.
// -----------------------------------------------

#include <string>

enum class CompressionType {
    NONE,
    GZIP,
    BZIP2,
    XZ
};

struct Options {
    CompressionType compression = CompressionType::NONE;
    // --- MODIFICACION 30/11/2026 ---
    bool verbose = false;
    std::string src_path;
    std::string dest_path;
};

enum class ParseArgsError {
    unknown_option,
    multiple_compression_options,
    missing_arguments,
    too_many_arguments
};

// -----------------------------------------------------
// 2. Gestion de errores, variables de entorno y señales.
// -----------------------------------------------------

#include <expected>
#include <system_error>

std::unexpected<std::system_error> system_error_from_errno(std::string context);

#include <optional> // std::optional

std::optional<std::string> get_environment_variable(const std::string& name);

std::expected<void, std::system_error> block_signals(); // UNIDAD3 -> Reemplaza a block_sigpipe()


// -------------------------------------------------------
// 3. Procesamiento de argumentos de la linea de comandos.
// -------------------------------------------------------

void format_usage();

std::expected<Options, ParseArgsError> parse_arguments(int argc, char* argv[]);


// -----------------------------------------------
// 4. Consultas al sistema de archivos (Unidad 1).
// -----------------------------------------------

bool is_directory(const std::string& path);
bool is_same_file(const std::string& src_path, const std::string& dest_path);
// --- MODIFICACION 30/11/2026 ---
#include <cstdint>
std::expected<std::uintmax_t, std::system_error> get_file_size(const std::string& path);

// ----------------------------------------------------------
// 5. Utilidades de compresion y busqueda en PATH (Unidad 2).   
// ----------------------------------------------------------

std::string get_compression_command(CompressionType compression);
std::string get_compression_extension(CompressionType compression);

#include <string_view> // std::string_view

std::optional<std::string> find_command(std::string_view command);


// ---------------------------------
// 6. Funciones principales de copia.
// ---------------------------------

#include <sys/types.h> // mode_t (permisos de archivo como 0644)
#include <stop_token>

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path,
std::stop_token stop_token, mode_t dest_perms = 0644); // UNIDAD 3 -> Añadimos stop_token

std::expected<void, std::system_error> copy_file_compressed(const std::string& src_path, const std::string& dest_path,
const std::string& compression_path, std::stop_token stop_token, mode_t dest_perms = 0644); // UNIDAD 3 -> Añadimos stop_token


#endif