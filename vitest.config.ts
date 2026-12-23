import { configDefaults, defineConfig } from 'vitest/config';

// lib/ はサブモジュール (Lapilli など、native/ の依存)、build-*/ は CMake が取ってきた依存 (Portus など)。そのテストは各リポで回すので、ここでは拾わない。
export default defineConfig({
  test: {
    exclude: [...configDefaults.exclude, 'lib/**', 'build-*/**'],
  },
});
