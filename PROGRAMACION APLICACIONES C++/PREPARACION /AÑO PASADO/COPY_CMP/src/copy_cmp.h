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

#ifndef COPY_CMP_H
#define COPY_CMP_H

#include <string>
#include <expected>
#include <system_error>
#include <optional>

// 1. Argumentos de la linea de comandos

bool check_args(int argc, char* argv[]);

// 2. Consultas al sistema de archivos.

bool is_reg_file(const std::string& path);

bool is_directory(const std::string& path);

bool file_exists(const std::string& path);

// 3. Manejo de errores 

std::unexpected<std::system_error> system_error_from_errno(std::string context);

// 4. Bloqueo de señales.

std::expected<void, std::system_error> block_sigusr1();

std::expected<void, std::system_error> wait_for_sigusr1();

// 5. Variable de entorno HOME

std::optional<std::string> get_environment_variable(const std::string& name);

// 6. Funciones de copia con XOR

// Si to_stdout = true -> escribe en STDOUT_FILENO(fd 1)
// Si to_stdout = false -> crea dest_path con 0664
std::expected<void, std::system_error> copy(const std::string& src_path, const std::string& dest_path, bool to_stdout = false, mode_t dest_perms = 0664);


// 7. Funcion de comparacion que usa la funcion de copia. (Parte 2)

std::expected<void, std::system_error> compare_with_ref(const std::string& src_path, const std::string& ref_path);

#endif