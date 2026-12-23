# Phoenix Animation

Phoenix is a free, open source 2D animation app for people who love to make drawings move. Sketch with brushes that respond to pressure and tilt, animate frame by frame, or let tweens and bones do some of the heavy lifting. If you have a folder of old FLA files, bring those too: Phoenix can open them, so you can pick up where you left off. When your animation is ready to meet the world, export it as a video, GIF, or image sequence. Phoenix runs on Windows, macOS, and Linux.

[Download Phoenix](https://phoenixanimate.com/get-started.html) · [User guide](https://phoenixanimate.com/) · [Make your first animation](https://phoenixanimate.com/first-animation.html) · [Changelog](CHANGELOG.md)

![Phoenix showing three flower characters on the stage, the timeline below, and the Properties panel on the right](website/assets/shots/hero.webp)

*Artwork by Anand Duncan.*

## Downloads

Download either edition for Windows x64, macOS on Apple silicon, or Linux x64. You can also [browse all releases](https://github.com/brendan-duncan/phoenix_release/releases) in the separate [phoenix_release repository](https://github.com/brendan-duncan/phoenix_release).

- **Phoenix** includes starter templates and guided tutorials. Some examples use AI-generated artwork.
- **Phoenix Studio** includes the same editing and export tools without the bundled templates, tutorials, or their artwork.

## FLA and XFL compatibility

Phoenix reads and writes FLA files and XFL folders used by Adobe Animate. Older binary FLA files (Adobe Flash CS4 and earlier) are import-only. Some content may change or be lost when saving, so keep the original and review the [known limitations](docs/fla-format.md#known-gaps-and-traps). For projects that use Phoenix-specific features, save a copy in the native [`.phx` format](docs/phx-format.md).

## Self-hosting

[Run Phoenix Cloud](cloud/README.md) locally or on your own server. The [website analytics collector](analytics/README.md) is optional.

## Contributing

### Report a bug

For security issues, follow the [private reporting instructions](SECURITY.md).

Choose **Help > Report a Bug** in Phoenix to fill in your version and operating system automatically, or use the [online report form](https://cloud.phoenixanimate.com/report). Include steps to reproduce the problem, what you expected, and what happened.

### Build from source

Phoenix uses C++20, Qt 6, and CMake. Follow the [build guide](docs/building.md) to set up your environment, compile Phoenix, and [run the tests](docs/building.md#tests). The [architecture overview](docs/architecture.md) maps out the source tree, and the [technical documentation](docs/README.md) covers individual subsystems.

When submitting a pull request, describe the change and how you tested it. For a bug fix, include a regression test when possible.

## AI disclosure

The developers used AI coding assistants, including Claude, to help write Phoenix's code, tests, and documentation. Some examples bundled with the Phoenix edition use AI-generated artwork; Phoenix Studio leaves them out.

We respect artists and their work. Phoenix has no built-in AI, and it never sends your artwork anywhere to train AI. If you want help from an AI assistant, you can choose to connect one you run yourself. What it reads is then covered by its provider's terms. See [Your artwork and AI](https://phoenixanimate.com/ai-assistants.html#your-artwork) for details.

## License

Phoenix is released under the [MIT License](LICENSE).

Phoenix is an independent project. Adobe and Flash are trademarks of Adobe Inc. Adobe does not sponsor or endorse Phoenix.
