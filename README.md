# Seashell

[![Documentation](https://img.shields.io/badge/docs-mdBook-blue)](https://juta-clo.github.io/Seashell/)

Seashell is a light, Unix-like interactive shell written in C.

Seashell aims to support most of your normal shell needs like scripting and
process management while also implementing native quality of life and
interactive features such as syntax highlighting, completion, and a
customizable REPL.

## Building and Running

Building Seashell requires [Xmake](https://xmake.io) and unibilium. Development
headers must be available for unibilium.

On Fedora with DNF:

```sh
sudo dnf install unibilium-devel
```

Clone the repository:

```sh
git clone --recurse-submodules https://github.com/Juta-clo/Seashell
cd Seashell
```

Then build and run from the project root:

```sh
xmake
./sea
```

## Configuration

Seashell supports reading a configuration file at `~/.searc`.

For example to configure the prompt:

```sh
# ~/.searc
# You can also specify a path with -e (--config-file)

sea_prompt() {
    echo $(pwd) '> '
}
```

The config file is written in the native Sea scripting language which is a
relatively close analogue to traditional POSIX shell syntax.

## License

Seashell is licensed under the MIT License. See [LICENSE](LICENSE) for details.
