#pragma once
#include "drainage/rainfall_result_cells.h"
#include "drainage/rainfall_result_geometry.h"
#include "drainage/storm_result.h"
#include "services/hydrology_server_client.h"
#include <QPointer>
#include <QCoreApplication>
#include <QTimer>
#include <functional>

// The rasters behind the flow directions and the cell inspection.
// StormResultView serializes these reads with the heatmap download.
class RainfallResultTools final : public QObject
{
public:
    using Metric = Rainfall::RasterMetric;
    enum class Work { Idle, Directions, Inspect };
    explicit RainfallResultTools(HydrologyServerClient *client) : client(client) {
        connect(client,&HydrologyServerClient::connectionReset,this,[this] { clear(); });
    }
    std::function<void()> changed;
    Work work() const { return active; }
    bool busy() const { return active != Work::Idle; }
    bool directionsReady() const { return complete; }
    const Rainfall::DepthGeometry &geometry() const { return grid; }
    // Directions of a very large result are those of the middle cells of
    // blocks; this is their grid. Otherwise it is the grid of the result.
    Rainfall::DepthGeometry directionGrid() const { return Rainfall::overviewGeometry(this->grid, this->block); }
    const std::vector<std::uint8_t> &directions() const { return links; }
    std::optional<Rainfall::Cell> selected;
    std::optional<double> area, runoff, depth, original_elevation, conditioned_elevation;
    // Read by inspectFlow(), once the server has calculated them.
    std::optional<double> volume, speed;
    std::optional<std::uint8_t> downstream;
    QString error;
    bool inspected = false;
    // The selected cell is a stream near the click, this many cells away.
    std::optional<Rainfall::Cell> snapped;
    // How far around a click to look for the strongest stream, in cells.
    struct Reach { double x, y; };
    // Everything but volume and speed has been read.
    bool flowMissing() const { return this->inspected && !busy() && !this->flow_asked && this->area.value_or(0.0) > 0.0; }
    void inspectFlow() {
        if (!flowMissing()) return;
        this->flow_asked=true; this->active=Work::Inspect; this->stage=FlowStage; nextInspection();
    }
    int progress() const {
        const Rainfall::DepthGeometry shown = directionGrid();
        return shown.valid() ? int(100.0*received/(double(shown.columns)*shown.rows)) : 0;
    }
    void clear() {
        cancel(); std::vector<std::uint8_t>().swap(links); complete=false; selected.reset(); inspected=false;
        area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); resetFlow(); error.clear();
        grid={}; job.clear(); scenario.clear(); endpoint=QUrl(); received=0; notify();
    }
    void cancel() {
        if (!busy()) return;
        ++generation; client->cancelRasterWindow();
        if (active == Work::Directions) { std::vector<std::uint8_t>().swap(links); complete=false; }
        else { selected.reset(); area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); resetFlow(); inspected=false; }
        active=Work::Idle; notify();
    }
    void clearInspection() {
        if (active == Work::Inspect) cancel();
        else if (selected || !error.isEmpty()) {
            selected.reset(); inspected=false; error.clear();
            area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); resetFlow();
            notify();
        }
    }
    // A grid overlay needs no raster request. Bind the completed result even
    // when the user has not enabled arrows or inspection.
    void setResult(const StormResult &result) {
        if (!busy() && configure(result)) notify();
    }
    void loadDirections(const StormResult &result) {
        if (busy() || !configure(result) || complete) return;
        error.clear(); x=y=0; received=0;
        try { 
            const Rainfall::DepthGeometry shown = directionGrid();
            links.resize(std::size_t(shown.columns)*shown.rows);
        } catch (const std::exception &) { fail(QCoreApplication::translate("RainfallResultTools","Direction raster allocation failed")); return; }
        active=Work::Directions; notify(); nextDirection();
    }
    bool inspect(const StormResult &result, double lon, double lat, const Reach &reach = Reach{0.0, 0.0}) {
        if (busy() || !configure(result)) return false;
        selected=Rainfall::cellAt(grid,lon,lat);
        area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); resetFlow(); inspected=false; error.clear();
        if (!selected) { error=QCoreApplication::translate("RainfallResultTools","Outside the result grid"); notify(); return false; }
        active=Work::Inspect; stage=0; notify();
        // A cell as large as the reach was meant itself.
        if (reach.x<1 && reach.y<1) nextInspection();
        else findStream((lon-grid.west)/grid.step_lon,(grid.north-lat)/grid.step_lat,reach);
        return true;
    }
private:
    HydrologyServerClient *client;
    Rainfall::DepthGeometry grid;
    Work active=Work::Idle;
    bool complete=false, depth_available=false;
    std::vector<std::uint8_t> links;
    QUrl endpoint;
    QString job,scenario;
    quint64 generation=0,received=0;
    int x=0,y=0,stage=0,block=1;
    bool flow_asked=false;
    // The first of the stages that read volume and speed.
    static constexpr int FlowStage=6;
    // One raster window holds the surroundings of a click.
    static constexpr double MaximumReachCells=255;
    // Less upstream land than this is a slope, not a stream.
    static constexpr double StreamAreaM2=1.0e5;
    void resetFlow() { this->volume.reset(); this->speed.reset(); this->snapped.reset(); this->flow_asked=false; }
    // Moves the selection to the cell with the largest contributing area near
    // the click, given in cells from the north-west corner, if that is a stream.
    void findStream(double column, double row, const Reach &wanted) {
        const Reach reach{std::clamp(wanted.x,0.5,MaximumReachCells),std::clamp(wanted.y,0.5,MaximumReachCells)};
        const Rainfall::Cell clicked=*this->selected;
        const int radius_x=int(std::floor(reach.x)), radius_y=int(std::floor(reach.y));
        Rainfall::DepthWindow w;
        w.x=std::max(0,clicked.x-radius_x); w.y=std::max(0,clicked.y-radius_y);
        w.width=std::min(this->grid.columns-1,clicked.x+radius_x)-w.x+1;
        w.height=std::min(this->grid.rows-1,clicked.y+radius_y)-w.y+1;
        const quint64 gen=this->generation;
        const QPointer<RainfallResultTools> self(this);
        if (!this->client->requestRasterWindow(Metric::ContributingArea,this->job,this->scenario,w.x,w.y,w.width,w.height,
          [self,gen,w,column,row,reach,clicked](HydrologyServerClient::RasterReply r) {
            if (!self || self->generation!=gen || self->active!=Work::Inspect) return;
            if (!r.ok()) { self->fail(r.error); return; }
            double largest=0, nearest=0;
            Rainfall::Cell found=clicked;
            for (int j=0;j<w.height;++j) for (int i=0;i<w.width;++i) {
                const Rainfall::Cell cell{w.x+i,w.y+j};
                const double distance=std::hypot((cell.x+.5-column)/reach.x,(cell.y+.5-row)/reach.y);
                const std::optional<double> value=
                    Rainfall::scalarSample(r.bytes.constData()+8*(std::ptrdiff_t(j)*w.width+i),8);
                if (distance>1 || !value || *value<StreamAreaM2) continue;
                if (*value>largest || (*value==largest && distance<nearest)) {
                    largest=*value; nearest=distance; found=cell;
                }
            }
            if (found.x!=clicked.x || found.y!=clicked.y) {
                self->selected=found;
                self->snapped=Rainfall::Cell{found.x-clicked.x,found.y-clicked.y};
                self->notify();
            }
            self->nextInspection();
          })) fail(QCoreApplication::translate("RainfallResultTools","Could not request result cell"));
    }
    void notify() { if (changed) changed(); }
    void fail(const QString &message) {
        if (active==Work::Directions) { std::vector<std::uint8_t>().swap(links); complete=false; }
        active=Work::Idle; error=message; notify();
    }
    bool configure(const StormResult &r) {
        if (r.endpoint.isEmpty() || r.endpoint!=client->endpoint() || r.job_id.isEmpty() || r.scenario_id.isEmpty()) {
            fail(QCoreApplication::translate("RainfallResultTools","Result is unavailable on the active Hydrology server")); return false;
        }
        const auto geometry=Rainfall::nativeResultGeometry(r.terrain);
        if (!geometry) {
            fail(QCoreApplication::translate("RainfallResultTools","Invalid result grid")); return false;
        }
        const auto &g=*geometry;
        // The compact direction cache is tied to an immutable terrain job.
        // Never index it using the geometry of another result.
        if (job!=r.job_id || scenario!=r.scenario_id || endpoint!=r.endpoint ||
            grid.columns!=g.columns || grid.rows!=g.rows || grid.west!=g.west ||
            grid.north!=g.north || grid.step_lon!=g.step_lon || grid.step_lat!=g.step_lat ||
            grid.sample_centres!=g.sample_centres) {
            std::vector<std::uint8_t>().swap(links); complete=false; selected.reset();
            inspected=false; area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); resetFlow();
        }
        grid=g; this->block=Rainfall::overviewStride(g); job=r.job_id; scenario=r.scenario_id; endpoint=r.endpoint;
        depth_available=r.depth_available;
        return true;
    }
    void nextDirection() {
        if (active!=Work::Directions) return;
        const auto w=Rainfall::nextWindow(directionGrid(),x,y);
        const Rainfall::DepthWindow cells=Rainfall::sourceWindow(this->grid,w,this->block);
        const auto gen=generation; QPointer<RainfallResultTools> self(this);
        if (!client->requestRasterWindow(Metric::Downstream,job,scenario,cells.x,cells.y,cells.width,cells.height,
          [self,gen,w,cells](HydrologyServerClient::RasterReply r) {
            if (!self || self->generation!=gen || self->active!=Work::Directions) return;
            if (!r.ok()) { self->fail(r.error); return; }
            const Rainfall::DepthGeometry shown=self->directionGrid();
            for (int j=0;j<w.height;++j) for (int i=0;i<w.width;++i) {
                const Rainfall::Cell middle=Rainfall::middleCell(cells,i,j,self->block);
                const auto d=Rainfall::direction(self->grid,middle,r.bytes.constData()+8*(j*w.width+i));
                if (!d) { self->fail(QCoreApplication::translate("RainfallResultTools","Invalid downstream link")); return; }
                self->links[std::size_t(w.y+j)*shown.columns+w.x+i]=*d;
            }
            self->received+=quint64(w.width)*w.height;
            self->x+=w.width;
            if (self->x==shown.columns) { self->x=0; self->y+=w.height; }
            if (self->y==shown.rows) { self->complete=true; self->active=Work::Idle; self->notify(); }
            else { self->notify(); QTimer::singleShot(0,self.data(),[self,gen] { if(self && self->generation==gen) self->nextDirection(); }); }
          },this->block)) fail(QCoreApplication::translate("RainfallResultTools","Could not request downstream raster"));
    }
    void nextInspection() {
        if (active!=Work::Inspect || !selected) return;
        if (stage==2 && !depth_available) ++stage;
        if (stage==3 && complete && this->block==1) {
            downstream=links[std::size_t(selected->y)*grid.columns+selected->x]; ++stage;
        }
        if (stage==FlowStage+2 || (stage==FlowStage && !this->flow_asked) || (stage==1 && area && *area==0)) {
            inspected=true; active=Work::Idle; notify(); return;
        }
        constexpr Metric metrics[]{Metric::ContributingArea,Metric::GeneratedRunoff,Metric::StandingDepth,
            Metric::Downstream,Metric::OriginalElevation,Metric::ConditionedElevation,
            Metric::StormVolume,Metric::FlowSpeed};
        const Metric metric=metrics[stage]; const auto cell=*selected;
        const auto gen=generation; QPointer<RainfallResultTools> self(this);
        if (!client->requestRasterWindow(metric,job,scenario,cell.x,cell.y,1,1,
          [self,gen,cell,metric](HydrologyServerClient::RasterReply r) {
            if (!self || self->generation!=gen || self->active!=Work::Inspect) return;
            if (!r.ok()) { self->fail(r.error); return; }
            if (metric==Metric::Downstream) {
                self->downstream=Rainfall::direction(self->grid,cell,r.bytes.constData());
                if (!self->downstream) { self->fail(QCoreApplication::translate("RainfallResultTools","Invalid downstream link")); return; }
            } else {
                const auto v=Rainfall::scalarSample(r.bytes.constData(),int(r.bytes.size()),Rainfall::isElevationMetric(metric));
                if (!v) { self->fail(QCoreApplication::translate("RainfallResultTools","Invalid result sample")); return; }
                if (metric==Metric::ContributingArea) self->area=v;
                else if (metric==Metric::GeneratedRunoff) self->runoff=v;
                else if (metric==Metric::OriginalElevation) self->original_elevation=v;
                else if (metric==Metric::ConditionedElevation) self->conditioned_elevation=v;
                else if (metric==Metric::StormVolume) self->volume=v;
                else if (metric==Metric::FlowSpeed) self->speed=v;
                else self->depth=v;
            }
            ++self->stage; self->nextInspection();
          })) fail(QCoreApplication::translate("RainfallResultTools","Could not request result cell"));
    }
};
