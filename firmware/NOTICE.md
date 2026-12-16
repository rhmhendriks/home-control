The display integration files under `main/display*`, `main/Kconfig.projbuild`,
and `main/project_include.cmake`
are derived from Guition's `display_lv_demo_widgets` example distributed with
`guition/guition_boards` 0.2.4 (MIT):
https://components.espressif.com/components/guition/guition_boards/versions/0.2.4/examples/display_lv_demo_widgets

The upstream notice for those files is reproduced below. It does not declare
a license for the rest of this project or for separate driver components.

```text
MIT License

Copyright (c) 2026 Guition-JC

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

The primary `partitions.csv` is the device's independently verified factory layout.
