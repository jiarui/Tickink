import { mount } from 'svelte';
import App from './App.svelte';
import './styles/app.css';
import { i18n } from './lib/i18n/index.svelte';
import { router } from './lib/router/router.svelte';

document.documentElement.lang = i18n.lang;
router.start();

const target = document.getElementById('app');
if (target === null) throw new Error('the #app element is missing');

mount(App, { target });
