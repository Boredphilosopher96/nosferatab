import { useEffect, useRef } from 'react';
import uPlot from 'uplot';
import 'uplot/dist/uPlot.min.css';
import { DAYS, VISITS } from './data.js';

const day = new Intl.DateTimeFormat('en-US', { month: 'short', day: 'numeric', timeZone: 'UTC' });

export default function Chart() {
  const box = useRef(null);
  const tip = useRef(null);

  useEffect(() => {
    const chart = new uPlot(
      {
        width: box.current.clientWidth,
        height: 240,
        legend: { show: false },
        cursor: { y: false, drag: { x: false, y: false } },
        tzDate: (seconds) => uPlot.tzDate(new Date(seconds * 1000), 'UTC'),
        series: [{}, { label: 'Visits', stroke: '#2563eb', width: 2, fill: '#dbeafe', points: { show: false } }],
        scales: { y: { range: [0, 8000] } },
        hooks: {
          setCursor: [
            (u) => {
              const { idx, left } = u.cursor;
              const seen = idx != null && left >= 0;
              tip.current.hidden = !seen;
              if (!seen) return;
              tip.current.textContent = `${day.format(DAYS[idx] * 1000)}: ${VISITS[idx].toLocaleString('en-US')} visits`;
              const x = u.over.offsetLeft + u.valToPos(DAYS[idx], 'x');
              tip.current.style.left = `${Math.min(x + 12, box.current.clientWidth - 160)}px`;
            },
          ],
        },
      },
      [DAYS, VISITS],
      box.current,
    );
    const resize = new ResizeObserver(() => chart.setSize({ width: box.current.clientWidth, height: 240 }));
    resize.observe(box.current);
    return () => {
      resize.disconnect();
      chart.destroy();
    };
  }, []);

  return (
    <div className="chart" ref={box}>
      <div className="tooltip" role="tooltip" ref={tip} hidden />
    </div>
  );
}
