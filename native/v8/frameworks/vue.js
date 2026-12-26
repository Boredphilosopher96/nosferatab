window.log = [];
const {createApp, ref, computed, onMounted, Transition} = Vue;
createApp({
  setup() {
    const n = ref(0), items = ref(['a', 'b', 'c']), text = ref('');
    onMounted(() => log.push('mounted'));
    return {n, items, text, twice: computed(() => n.value * 2)};
  },
  template: `<div id="app" :class="{hot: n > 1}" :style="{color: 'red', marginTop: '4px'}">
    <button id="inc" @click="n++">n={{ n }}</button><b v-if="n">{{ twice }}</b><i v-else>none</i>
    <button id="rev" @click="items.reverse()">rev</button>
    <input id="in" v-model="text"><p id="echo">{{ text }}</p>
    <ul><li v-for="i in items" :key="i" :data-item="i">{{ i }}</li></ul></div>`
}).mount('#root');
