/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 04/12/2026
**/

#ifndef COPY_U1_H
#define COPY_U1_H


// ------------------------------------------------
// 1. Estructuras y enumeraciones de configuracion.
// ------------------------------------------------

#include <string>

struct Options {
    
    enum class CompressionType {
        NONE,
        GZIP,
        BZIP2,
        XZ
    };

    CompressionType compression = CompressionType::NONE;
    std::string src_path;
    std::string dest_path;
};

enum class ParseArgsError {
    unknown_option,
    missing_arguments,
    too_many_arguments,
    multiple_compression_options
};


// --------------------------------
// 2. Gestion de errores y señales.
// --------------------------------

#include <expected>
#include <system_error>

std::unexpected<std::system_error> system_error_from_errno(std::string context);

std::expected<void, std::system_error> block_sigpipe();



// -----------------------------------------------
// 3. Procesar argumentos de la linea de comandos.
// -----------------------------------------------

void format_usage();

std::expected<Options, ParseArgsError> parse_arguments(int argc, char* argv[]);


// -------------------------------------------
// 3. Funciones auxiliares para la compresion.
// -------------------------------------------

std::string get_compression_command(Options::CompressionType compression);

std::string get_compression_extension(Options::CompressionType compression);


// -------------------------------------------
// 4. Consulta de la variable de entorno PATH. 
// -------------------------------------------

#include <optional> // std::optional()
#include <string_view> // std::string_view

std::optional<std::string> get_environment_variable(const std::string& name);

// --------------------------------
// 5. Busqueda del comando en PATH.
// --------------------------------

std::optional<std::string> find_command(std::string_view command);


// ------------------------------------
// 6. Consultas al sistema de archivos.
// ------------------------------------

bool is_directory(const std::string& path);
bool is_same_file(const std::string& src_path, const std::string& dest_path);


// ------------------------------
// 7. Funcion principal de copia.
// ------------------------------

#include <sys/types.h> // mode_t

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, mode_t dest_perms = 0644);

std::expected<void, std::system_error> copy_file_compressed(const std::string& src_path, const std::string& dest_path, 
const std::string& compression_path, mode_t dest_perms = 0644);

#endif
